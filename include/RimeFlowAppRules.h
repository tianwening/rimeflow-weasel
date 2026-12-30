#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rimeflow {

enum class AppInputMode : DWORD {
  Chinese = 0,
  English = 1,
};

enum class AppDefaultMode : DWORD {
  FollowCurrent = 0,
  Chinese = 1,
  English = 2,
};

struct AppRuleEntry {
  std::wstring app_id;
  bool has_rule = false;
  AppInputMode rule_mode = AppInputMode::Chinese;
  bool has_override = false;
  AppInputMode override_mode = AppInputMode::Chinese;
};

inline std::wstring NormalizeAppId(std::wstring app_id) {
  while (!app_id.empty() &&
         (app_id.front() == L' ' || app_id.front() == L'\t')) {
    app_id.erase(app_id.begin());
  }
  while (!app_id.empty() && (app_id.back() == L' ' || app_id.back() == L'\t')) {
    app_id.pop_back();
  }
  std::transform(app_id.begin(), app_id.end(), app_id.begin(), [](wchar_t c) {
    return static_cast<wchar_t>(std::towlower(c));
  });
  return app_id;
}

class AppRulesStore {
 public:
  bool enabled = true;
  AppDefaultMode default_mode = AppDefaultMode::FollowCurrent;
  std::map<std::wstring, AppInputMode> rules;
  std::map<std::wstring, AppInputMode> overrides;

  static constexpr LPCWSTR kRegistryKey =
      L"Software\\Rime\\RimeFlow\\AppInputRules";

  static AppRulesStore Load() {
    AppRulesStore store;
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, KEY_READ, &root) ==
        ERROR_SUCCESS) {
      store.enabled = ReadDword(root, L"Enabled", 1) != 0;
      const DWORD default_mode = ReadDword(root, L"DefaultMode", 0);
      if (default_mode <= static_cast<DWORD>(AppDefaultMode::English)) {
        store.default_mode = static_cast<AppDefaultMode>(default_mode);
      } else {
        store.default_mode = AppDefaultMode::FollowCurrent;
      }
      ReadModeMap(root, L"Rules", store.rules);
      ReadModeMap(root, L"Overrides", store.overrides);
      RegCloseKey(root);
    }
    return store;
  }

  bool Save() const {
    HKEY root = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKey, 0, nullptr, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &root,
                        nullptr) != ERROR_SUCCESS) {
      return false;
    }
    const bool ok =
        WriteDword(root, L"Enabled", enabled ? 1 : 0) &&
        WriteDword(root, L"DefaultMode", static_cast<DWORD>(default_mode)) &&
        WriteModeMap(root, L"Rules", rules) &&
        WriteModeMap(root, L"Overrides", overrides);
    RegCloseKey(root);
    return ok;
  }

  bool ResolveAsciiMode(const std::wstring& app_id, bool& ascii_mode) const {
    if (!enabled) {
      return false;
    }
    const std::wstring normalized = NormalizeAppId(app_id);
    if (normalized.empty()) {
      return false;
    }
    auto it = overrides.find(normalized);
    if (it != overrides.end()) {
      ascii_mode = it->second == AppInputMode::English;
      return true;
    }
    it = rules.find(normalized);
    if (it != rules.end()) {
      ascii_mode = it->second == AppInputMode::English;
      return true;
    }
    switch (default_mode) {
      case AppDefaultMode::Chinese:
        ascii_mode = false;
        return true;
      case AppDefaultMode::English:
        ascii_mode = true;
        return true;
      default:
        return false;
    }
  }

  static bool ResolveAsciiModeForApp(const std::wstring& app_id,
                                     bool& ascii_mode) {
    return Load().ResolveAsciiMode(app_id, ascii_mode);
  }

  static bool RecordManualAsciiMode(const std::wstring& app_id,
                                    bool ascii_mode) {
    AppRulesStore store = Load();
    if (!store.enabled) {
      return false;
    }
    const std::wstring normalized = NormalizeAppId(app_id);
    if (normalized.empty()) {
      return false;
    }
    const AppInputMode mode =
        ascii_mode ? AppInputMode::English : AppInputMode::Chinese;
    auto it = store.overrides.find(normalized);
    if (it != store.overrides.end() && it->second == mode) {
      return true;
    }
    store.overrides[normalized] = mode;
    return store.Save();
  }

  void SetRule(const std::wstring& app_id, AppInputMode mode) {
    const std::wstring normalized = NormalizeAppId(app_id);
    if (normalized.empty()) {
      return;
    }
    rules[normalized] = mode;
    overrides.erase(normalized);
  }

  void ClearRule(const std::wstring& app_id) {
    const std::wstring normalized = NormalizeAppId(app_id);
    rules.erase(normalized);
    overrides.erase(normalized);
  }

  void ClearOverride(const std::wstring& app_id) {
    overrides.erase(NormalizeAppId(app_id));
  }

  std::vector<AppRuleEntry> Entries() const {
    std::set<std::wstring> app_ids;
    for (const auto& item : rules) {
      app_ids.insert(item.first);
    }
    for (const auto& item : overrides) {
      app_ids.insert(item.first);
    }
    std::vector<AppRuleEntry> entries;
    entries.reserve(app_ids.size());
    for (const auto& app_id : app_ids) {
      AppRuleEntry entry;
      entry.app_id = app_id;
      auto rule = rules.find(app_id);
      if (rule != rules.end()) {
        entry.has_rule = true;
        entry.rule_mode = rule->second;
      }
      auto override_mode = overrides.find(app_id);
      if (override_mode != overrides.end()) {
        entry.has_override = true;
        entry.override_mode = override_mode->second;
      }
      entries.push_back(entry);
    }
    return entries;
  }

 private:
  static DWORD ReadDword(HKEY key, LPCWSTR name, DWORD fallback) {
    DWORD value = fallback;
    DWORD size = sizeof(value);
    DWORD type = 0;
    if (RegQueryValueExW(key, name, nullptr, &type,
                         reinterpret_cast<LPBYTE>(&value),
                         &size) == ERROR_SUCCESS &&
        type == REG_DWORD && size == sizeof(value)) {
      return value;
    }
    return fallback;
  }

  static bool WriteDword(HKEY key, LPCWSTR name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD,
                          reinterpret_cast<const BYTE*>(&value),
                          sizeof(value)) == ERROR_SUCCESS;
  }

  static void ReadModeMap(HKEY root,
                          LPCWSTR subkey,
                          std::map<std::wstring, AppInputMode>& modes) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
      return;
    }
    WCHAR name[1024] = {0};
    for (DWORD index = 0;; ++index) {
      DWORD name_length = _countof(name);
      DWORD type = 0;
      DWORD data = 0;
      DWORD data_size = sizeof(data);
      const LONG status =
          RegEnumValueW(key, index, name, &name_length, nullptr, &type,
                        reinterpret_cast<LPBYTE>(&data), &data_size);
      if (status == ERROR_NO_MORE_ITEMS) {
        break;
      }
      if (status != ERROR_SUCCESS || type != REG_DWORD ||
          data_size != sizeof(data) || data > 1) {
        continue;
      }
      const std::wstring app_id = NormalizeAppId(name);
      if (!app_id.empty()) {
        modes[app_id] = static_cast<AppInputMode>(data);
      }
    }
    RegCloseKey(key);
  }

  static bool WriteModeMap(HKEY root,
                           LPCWSTR subkey,
                           const std::map<std::wstring, AppInputMode>& modes) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
      return false;
    }

    std::vector<std::wstring> existing_names;
    WCHAR name[4096] = {0};
    for (DWORD index = 0;; ++index) {
      DWORD name_length = _countof(name);
      const LONG status = RegEnumValueW(key, index, name, &name_length, nullptr,
                                        nullptr, nullptr, nullptr);
      if (status == ERROR_NO_MORE_ITEMS) {
        break;
      }
      if (status == ERROR_SUCCESS) {
        existing_names.emplace_back(name, name_length);
      }
    }
    for (const auto& existing_name : existing_names) {
      RegDeleteValueW(key, existing_name.c_str());
    }

    bool ok = true;
    for (const auto& item : modes) {
      const DWORD value = static_cast<DWORD>(item.second);
      if (RegSetValueExW(key, item.first.c_str(), 0, REG_DWORD,
                         reinterpret_cast<const BYTE*>(&value),
                         sizeof(value)) != ERROR_SUCCESS) {
        ok = false;
      }
    }
    RegCloseKey(key);
    return ok;
  }
};

}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
