#pragma once

#ifdef RIMEFLOW_BUILD

#include <WeaselConstants.h>
#include <WeaselUtility.h>
#include <winsparkle.h>
#include <string>

namespace rimeflow {
namespace update {

constexpr const char* kAppcastUrl =
    "https://github.com/tianwening/rimeflow/releases/latest/download/windows-appcast.xml";
constexpr const char* kEdDsaPublicKey = "CV+nQ1ugrGf8bJ8ABxbFptngaThnZBNXTcufMMtMdE8=";
constexpr const char* kRegistryPath = "Software\\Rime\\Weasel\\Updates";

inline std::wstring GetBuildVersionWide() {
#ifdef FILE_VERSION
  std::string raw = VERSION_STR(FILE_VERSION);
  if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
    raw = raw.substr(1, raw.size() - 2);
  }
  return acptow(raw);
#else
  return std::wstring();
#endif
}

inline bool ConfigureWinSparkle() {
  win_sparkle_set_registry_path(kRegistryPath);
  const LANGID lang_id = GetThreadUILanguage();
  if (lang_id == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL)) {
    win_sparkle_set_lang("zh-TW");
  } else if (lang_id == MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)) {
    win_sparkle_set_lang("zh-CN");
  } else {
    win_sparkle_set_lang("en");
  }

  const std::wstring build_version = GetBuildVersionWide();
  if (!build_version.empty()) {
    win_sparkle_set_app_build_version(build_version.c_str());
  }

  win_sparkle_set_appcast_url(kAppcastUrl);
  return win_sparkle_set_eddsa_public_key(kEdDsaPublicKey) == 1;
}

inline bool CheckForUpdates() {
  if (!ConfigureWinSparkle()) {
    return false;
  }
  win_sparkle_check_update_with_ui();
  return true;
}

}  // namespace update
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
