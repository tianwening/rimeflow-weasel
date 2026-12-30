#pragma once

#include <windows.h>
#include <dpapi.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "Crypt32.lib")

namespace rimeflow {
namespace sync {

class DpapiStateStore {
 public:
  explicit DpapiStateStore(std::filesystem::path state_path = {})
      : path_(state_path.empty() ? DefaultStatePath() : std::move(state_path)) {}

  static std::filesystem::path DefaultStatePath() {
    wchar_t env_path[MAX_PATH] = {0};
    DWORD env_len = GetEnvironmentVariableW(L"RIMEFLOW_SYNC_STATE_PATH", env_path, _countof(env_path));
    if (env_len > 0 && env_len < _countof(env_path)) {
      return std::filesystem::path(env_path);
    }
    PWSTR local_app_data = nullptr;
    std::filesystem::path base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &local_app_data)) &&
        local_app_data != nullptr) {
      base = local_app_data;
      CoTaskMemFree(local_app_data);
    } else {
      wchar_t expanded[MAX_PATH] = {0};
      ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", expanded, _countof(expanded));
      base = expanded;
    }
    return base / L"RimeFlow" / L"sync_state.dpapi";
  }

  const std::filesystem::path& path() const { return path_; }

  bool Load(std::string& out_json) const {
    out_json.clear();
    std::error_code ec;
    if (!std::filesystem::exists(path_, ec)) {
      return true;
    }
    std::ifstream in(path_, std::ios::binary);
    if (!in.is_open()) {
      return false;
    }
    std::vector<BYTE> cipher((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
    in.close();
    if (cipher.empty()) {
      return true;
    }

    DATA_BLOB in_blob{};
    in_blob.pbData = cipher.data();
    in_blob.cbData = static_cast<DWORD>(cipher.size());

    DATA_BLOB entropy = EntropyBlob();
    DATA_BLOB out_blob{};
    if (!CryptUnprotectData(&in_blob, nullptr, &entropy, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
      return false;
    }

    out_json.assign(reinterpret_cast<const char*>(out_blob.pbData),
                    static_cast<size_t>(out_blob.cbData));
    SecureZeroMemory(out_blob.pbData, out_blob.cbData);
    LocalFree(out_blob.pbData);
    return true;
  }

  bool Save(const std::string& state_json) const {
    std::error_code ec;
    std::filesystem::path parent = path_.parent_path();
    if (!parent.empty()) {
      std::filesystem::create_directories(parent, ec);
      if (ec) {
        return false;
      }
    }

    std::vector<BYTE> plain(state_json.begin(), state_json.end());
    DATA_BLOB in_blob{};
    in_blob.pbData = plain.empty() ? nullptr : plain.data();
    in_blob.cbData = static_cast<DWORD>(plain.size());

    DATA_BLOB entropy = EntropyBlob();
    DATA_BLOB out_blob{};
    BOOL ok = CryptProtectData(&in_blob, L"RimeFlow Sync State", &entropy,
                               nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                               &out_blob);
    if (!plain.empty()) {
      SecureZeroMemory(plain.data(), plain.size());
    }
    if (!ok) {
      return false;
    }

    std::filesystem::path tmp_path = path_;
    tmp_path += L".tmp";
    bool written = false;
    {
      std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
      if (out.is_open()) {
        out.write(reinterpret_cast<const char*>(out_blob.pbData),
                  static_cast<std::streamsize>(out_blob.cbData));
        out.flush();
        written = out.good();
      }
    }
    LocalFree(out_blob.pbData);
    if (!written) {
      DeleteFileW(tmp_path.c_str());
      return false;
    }
    if (!MoveFileExW(tmp_path.c_str(), path_.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      DeleteFileW(tmp_path.c_str());
      return false;
    }
    return true;
  }

 private:
  static DATA_BLOB EntropyBlob() {
    static const char kEntropy[] = "RimeFlow.SyncState.DPAPI.v1";
    DATA_BLOB blob{};
    blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1);
    return blob;
  }

  std::filesystem::path path_;
};

}  // namespace sync
}  // namespace rimeflow
