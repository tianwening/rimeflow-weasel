#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "RimeFlowAppearanceSession.h"

#include <WeaselUtility.h>
#include <WeaselStyleKeys.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

namespace rimeflow {
namespace settings {

namespace {

RimeLeversApi* LeversApi() {
  RimeApi* rime = rime_get_api();
  if (!rime) {
    return nullptr;
  }
  RimeModule* module = rime->find_module("levers");
  return module ? reinterpret_cast<RimeLeversApi*>(module->get_api()) : nullptr;
}

bool ReadWholeFile(const std::filesystem::path& path,
                   std::string& data,
                   bool& exists,
                   std::string& error) {
  exists = false;
  data.clear();
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    if (GetLastError() == ERROR_FILE_NOT_FOUND ||
        GetLastError() == ERROR_PATH_NOT_FOUND) {
      return true;
    }
    error = "无法读取配置文件属性";
    return false;
  }
  exists = true;
  if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
      0) {
    error = "配置文件不是安全的普通文件";
    return false;
  }
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法读取配置文件";
    return false;
  }
  LARGE_INTEGER size = {};
  if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
      size.QuadPart > 8 * 1024 * 1024) {
    CloseHandle(file);
    error = "配置文件大小异常";
    return false;
  }
  data.resize(static_cast<size_t>(size.QuadPart));
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD read = 0;
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(data.size() - offset, 1u << 20));
    if (!ReadFile(file, data.data() + offset, chunk, &read, nullptr) ||
        read == 0) {
      CloseHandle(file);
      error = "读取配置文件失败";
      return false;
    }
    offset += read;
  }
  CloseHandle(file);
  return true;
}

bool WriteWholeFileAtomic(const std::filesystem::path& path,
                          const std::string& data,
                          std::string& error) {
  const std::filesystem::path temp =
      path.parent_path() /
      (L".rimeflow-settings-rb-" + std::to_wstring(GetCurrentProcessId()) +
       L"-" + std::to_wstring(GetCurrentThreadId()));
  HANDLE file = CreateFileW(
      temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    error = "无法创建恢复临时文件";
    return false;
  }
  size_t offset = 0;
  bool ok = true;
  while (offset < data.size()) {
    DWORD written = 0;
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(data.size() - offset, 1u << 20));
    if (!WriteFile(file, data.data() + offset, chunk, &written, nullptr) ||
        written == 0) {
      ok = false;
      break;
    }
    offset += written;
  }
  FlushFileBuffers(file);
  CloseHandle(file);
  if (!ok) {
    DeleteFileW(temp.c_str());
    error = "写入恢复临时文件失败";
    return false;
  }
  if (!MoveFileExW(temp.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(temp.c_str());
    error = "恢复配置文件失败";
    return false;
  }
  return true;
}

class ScopedDefaultSettings {
 public:
  ScopedDefaultSettings() {
    api_ = LeversApi();
    if (!api_) {
      return;
    }
    settings_ =
        api_->custom_settings_init("default", "Rime::SwitcherSettings");
  }
  ~ScopedDefaultSettings() {
    if (api_ && settings_) {
      api_->custom_settings_destroy(settings_);
    }
  }
  bool Load() {
    return api_ && settings_ && api_->load_settings(settings_);
  }
  bool Config(RimeConfig* config) {
    return api_ && settings_ && api_->settings_get_config(settings_, config);
  }
  bool Save() {
    if (!api_ || !settings_) {
      return false;
    }
    if (!api_->settings_is_modified(settings_)) {
      return true;
    }
    return api_->save_settings(settings_) != False;
  }
  RimeLeversApi* api() const { return api_; }
  RimeCustomSettings* settings() const { return settings_; }

 private:
  RimeLeversApi* api_ = nullptr;
  RimeCustomSettings* settings_ = nullptr;
};

struct ThemeSchemePatch {
  std::string id;
  ThemeScheme scheme;
};

std::vector<ThemeSchemePatch> UserThemeSchemes(
    const std::vector<ThemeRecord>& themes) {
  std::vector<ThemeSchemePatch> result;
  for (const auto& theme : themes) {
    if (!theme.is_user()) {
      continue;
    }
    ThemeScheme light = theme.light;
    ThemeScheme dark = theme.dark;
    if (!light.values.count("name") || light.values["name"].empty()) {
      light.values["name"] = theme.title;
    }
    if (!dark.values.count("name") || dark.values["name"].empty()) {
      dark.values["name"] = theme.title;
    }
    result.push_back({theme.light_scheme_id, std::move(light)});
    result.push_back({theme.dark_scheme_id, std::move(dark)});
  }
  return result;
}

bool SetStyleKey(UIStyleSettings& style,
                 const std::string& key,
                 const std::string& value,
                 std::string& error) {
  if (key == "style/font_face" || key == "style/label_font_face" ||
      key == "style/comment_font_face") {
    if (!style.SetCustomString(key, value)) {
      error = "无法写入字体设置：" + key;
      return false;
    }
    return true;
  }
  if (key == "style/font_point" || key == "style/label_font_point" ||
      key == "style/comment_font_point") {
    char* end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0' || parsed <= 0 ||
        parsed > 200) {
      error = "字体字号无效";
      return false;
    }
    if (!style.SetCustomInt(key, static_cast<int>(parsed))) {
      error = "无法写入字号设置：" + key;
      return false;
    }
    return true;
  }
  const auto& keys = weasel::GetStyleKeys();
  const auto it = std::find_if(keys.begin(), keys.end(),
                               [&](const weasel::StyleKeyInfo& info) {
                                 return key == info.key;
                               });
  if (it == keys.end()) {
    return true;
  }
  if (it->type == weasel::StyleValueType::Theme) {
    if (!style.SetCustomString(key, value)) {
      error = "无法写入外观选项：" + key;
      return false;
    }
    return true;
  }
  if (it->type == weasel::StyleValueType::Int) {
    char* end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0') {
      error = "无效整数：" + key;
      return false;
    }
    if (!style.SetCustomInt(key, static_cast<int>(parsed))) {
      error = "无法写入数值设置：" + key;
      return false;
    }
    return true;
  }
  if (it->type == weasel::StyleValueType::Boolean) {
    if (value != "true" && value != "false") {
      error = "无效布尔值：" + key;
      return false;
    }
    if (!style.SetCustomBool(key, value == "true")) {
      error = "无法写入开关设置：" + key;
      return false;
    }
    return true;
  }
  if (!style.SetCustomString(key, value)) {
    error = "无法写入文本设置：" + key;
    return false;
  }
  return true;
}

std::string FormatColor(int value) {
  char buffer[24] = {};
  sprintf_s(buffer, sizeof(buffer), "0x%08X",
            static_cast<unsigned int>(value));
  return buffer;
}

bool LoadExternalScheme(UIStyleSettings& style,
                        const ColorSchemeInfo& info,
                        ThemeRecord& out) {
  std::vector<ColorSettingInfo> settings;
  if (!style.GetColorSettings(info.color_scheme_id, &settings)) {
    return false;
  }
  ThemeScheme scheme;
  for (const auto& item : settings) {
    if (item.defined) {
      scheme.values[item.key] = item.value;
    }
  }
  if (!info.name.empty()) {
    scheme.values["name"] = info.name;
  }
  out = ThemeRecord();
  out.identifier = "external:" + info.color_scheme_id;
  out.title = info.name.empty() ? info.color_scheme_id : info.name;
  out.detail = "外部配色（只读）";
  out.origin = ThemeOrigin::ProtectedExternal;
  out.light_scheme_id = info.color_scheme_id;
  out.dark_scheme_id = info.color_scheme_id;
  out.light = scheme;
  out.dark = scheme;
  return true;
}

}  // namespace

bool EnsureUserConfigFile(const wchar_t* file_name, std::string& error) {
  const std::filesystem::path path = WeaselUserDataPath() / file_name;
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec) {
    error = "无法创建用户配置目录";
    return false;
  }
  const DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES) {
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY |
                       FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
      error = "配置文件不是安全的普通文件";
      return false;
    }
    return true;
  }
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    if (GetLastError() == ERROR_FILE_EXISTS) {
      return true;
    }
    error = "无法创建用户配置文件";
    return false;
  }
  CloseHandle(file);
  return true;
}

ThemeStore CreateSettingsThemeStore() {
  return ThemeStore();
}

void LoadStyleValues(UIStyleSettings& style,
                     std::map<std::string, std::string>& values) {
  values.clear();
  for (const auto& info : weasel::GetStyleKeys()) {
    if (info.type == weasel::StyleValueType::Theme) {
      continue;
    }
    std::string value;
    if (style.GetStyleValue(info, &value)) {
      values[info.key] = value;
    }
  }
  values["style/font_face"] = WideToUtf8(style.font_face);
  values["style/label_font_face"] = WideToUtf8(style.label_font_face);
  values["style/comment_font_face"] = WideToUtf8(style.comment_font_face);
  values["style/font_point"] = std::to_string(style.font_point);
  values["style/label_font_point"] = std::to_string(style.label_font_point);
  values["style/comment_font_point"] =
      std::to_string(style.comment_font_point);
}

bool ApplyStyleKeyValue(UIStyleSettings& style,
                        const std::string& key,
                        const std::string& value,
                        std::string& error) {
  return SetStyleKey(style, key, value, error);
}

std::map<std::string, std::string> LoadDefaultAppearanceStyleValues() {
  UIStyleSettings style;
  if (!style.IsAvailable()) {
    return {};
  }
  return style.LoadBaseStyleDefaults();
}

bool LoadDefaultPageSize(int& value, std::string& error) {
  std::string file_error;
  if (!EnsureUserConfigFile(L"default.custom.yaml", file_error)) {
    error = file_error;
    return false;
  }
  ScopedDefaultSettings settings;
  if (!settings.api() || !settings.settings()) {
    error = "Rime levers 模块不可用";
    return false;
  }
  settings.Load();
  RimeConfig config = {};
  if (!settings.Config(&config)) {
    error = "无法读取默认配置";
    return false;
  }
  int page_size = 0;
  if (rime_get_api()->config_get_int(&config, "menu/page_size",
                                     &page_size) &&
      page_size >= 3 && page_size <= 9) {
    value = page_size;
  } else {
    value = 5;
  }
  return true;
}

bool SaveDefaultPageSize(int value, std::string& error) {
  if (value < 3 || value > 9) {
    error = "每页候选数超出范围";
    return false;
  }
  std::string file_error;
  if (!EnsureUserConfigFile(L"default.custom.yaml", file_error)) {
    error = file_error;
    return false;
  }
  ScopedDefaultSettings settings;
  if (!settings.api() || !settings.settings()) {
    error = "Rime levers 模块不可用";
    return false;
  }
  if (!settings.Load()) {
    error = "无法加载默认用户配置";
    return false;
  }
  if (!settings.api()->customize_int(settings.settings(), "menu/page_size",
                                     value)) {
    error = "无法更新每页候选数";
    return false;
  }
  if (!settings.Save()) {
    error = "无法保存默认用户配置";
    return false;
  }
  return true;
}

bool ReconcileUserThemesInternal(
    UIStyleSettings& style,
    const std::vector<ThemeRecord>& remaining_user_themes,
    const ThemeRecord* fallback,
    const std::string& dark_scheme_override,
    bool has_dark_override,
    const std::vector<std::string>& removed_scheme_ids,
    bool save,
    std::string& error) {
  if (!style.IsAvailable()) {
    error = "Rime 样式设置不可用";
    return false;
  }
  std::set<std::string> removed(removed_scheme_ids.begin(),
                                removed_scheme_ids.end());
  std::vector<ColorSchemeInfo> presets;
  if (style.GetPresetColorSchemes(&presets)) {
    for (const auto& preset : presets) {
      if (preset.color_scheme_id.rfind("rimeflow_user_", 0) == 0) {
        removed.insert(preset.color_scheme_id);
      }
    }
  }
  const auto schemes = UserThemeSchemes(remaining_user_themes);
  std::set<std::string> remaining_ids;
  for (const auto& item : schemes) {
    remaining_ids.insert(item.id);
  }
  for (const auto& item : schemes) {
    removed.erase(item.id);
  }
  for (const auto& id : removed) {
    if (!style.RemoveCustomKey("preset_color_schemes/" + id)) {
      error = "无法移除旧皮肤配色：" + id;
      return false;
    }
  }
  for (const auto& item : schemes) {
    if (!style.SetCustomMap("preset_color_schemes/" + item.id,
                            item.scheme.values)) {
      error = "无法注册自定义皮肤配色：" + item.id;
      return false;
    }
  }
  if (fallback) {
    if (!style.SetCustomString("style/color_scheme",
                               fallback->light_scheme_id)) {
      error = "无法设置回退皮肤";
      return false;
    }
    const std::string dark_id =
        has_dark_override ? dark_scheme_override : fallback->dark_scheme_id;
    if (!dark_id.empty() &&
        !style.SetCustomString("style/color_scheme_dark", dark_id)) {
      error = "无法设置回退暗色配色";
      return false;
    }
  } else if (has_dark_override && !dark_scheme_override.empty()) {
    if (!style.SetCustomString("style/color_scheme_dark",
                               dark_scheme_override)) {
      error = "无法设置暗色配色引用";
      return false;
    }
  }
  if (save && !style.SaveSettings()) {
    error = "无法保存外观配置";
    return false;
  }
  return true;
}

bool ReconcileUserThemes(
    UIStyleSettings& style,
    const std::vector<ThemeRecord>& remaining_user_themes,
    const ThemeRecord* fallback,
    const std::string& dark_scheme_override,
    bool has_dark_override,
    const std::vector<std::string>& removed_scheme_ids,
    std::string& error) {
  return ReconcileUserThemesInternal(
      style, remaining_user_themes, fallback, dark_scheme_override,
      has_dark_override, removed_scheme_ids, true, error);
}

AppearanceSession::AppearanceSession() : store_(CreateSettingsThemeStore()) {}

AppearanceSession::~AppearanceSession() = default;

bool AppearanceSession::IsReady() const {
  return style_ && style_->IsAvailable();
}

bool AppearanceSession::Initialize(std::string& error) {
  std::string file_error;
  if (!EnsureUserConfigFile(L"weasel.custom.yaml", file_error)) {
    error = file_error;
    return false;
  }
  style_ = std::make_unique<UIStyleSettings>();
  if (!style_->IsAvailable()) {
    error = "Rime levers 模块不可用，无法编辑外观";
    return false;
  }
  if (!style_->Load()) {
    error = "无法加载外观配置";
    return false;
  }
  return Reload(error);
}

bool AppearanceSession::Reload(std::string& error) {
  if (!style_ || !style_->IsAvailable()) {
    error = "Rime levers 模块不可用";
    return false;
  }
  if (!style_->Load()) {
    error = "无法加载外观配置";
    return false;
  }
  ThemeCatalog catalog = store_.LoadCatalog();
  for (const auto& issue : catalog.issues) {
    error = issue.second;
  }
  return BuildSnapshot(*style_, catalog, snapshot_, error);
}

void AppearanceSession::AppendExternalSchemes(UIStyleSettings& style,
                                              ThemeCatalog& catalog) const {
  std::vector<ColorSchemeInfo> presets;
  if (!style.GetPresetColorSchemes(&presets)) {
    return;
  }
  std::set<std::string> known;
  for (const auto& theme : catalog.themes) {
    known.insert(theme.light_scheme_id);
    known.insert(theme.dark_scheme_id);
  }
  for (const auto& preset : presets) {
    if (known.count(preset.color_scheme_id) != 0 ||
        preset.color_scheme_id.rfind("rimeflow_user_", 0) == 0) {
      continue;
    }
    ThemeRecord external;
    if (LoadExternalScheme(style, preset, external)) {
      catalog.themes.push_back(std::move(external));
    }
  }
}

bool AppearanceSession::ResolveTheme(UIStyleSettings& style,
                                     ThemeCatalog& catalog,
                                     const std::string& theme_id,
                                     ThemeRecord& out,
                                     std::string& error) const {
  if (theme_id.rfind("external:", 0) == 0) {
    AppendExternalSchemes(style, catalog);
  }
  if (const ThemeRecord* record = catalog.Find(theme_id)) {
    if (record->is_user()) {
      std::string identity_error;
      ThemeFileIdentity identity;
      if (!store_.CaptureUserThemeIdentity(*record, identity, identity_error)) {
        error = "自定义皮肤已失效：" + record->title +
                (identity_error.empty() ? std::string() : "（" +
                                                          identity_error + "）");
        return false;
      }
    }
    out = *record;
    return true;
  }
  error = "所选皮肤已不存在，请刷新后重试";
  return false;
}

bool AppearanceSession::BuildSnapshot(UIStyleSettings& style,
                                      const ThemeCatalog& input_catalog,
                                      AppearanceSnapshot& out,
                                      std::string& error) const {
  ThemeCatalog catalog = input_catalog;
  AppendExternalSchemes(style, catalog);
  out = AppearanceSnapshot();
  out.catalog = std::move(catalog);
  out.mode = static_cast<AppearanceMode>(GetRimeFlowAppearanceMode());
  out.configured_light_scheme_id = style.GetActiveColorScheme();
  out.configured_dark_scheme_id = style.GetDarkColorScheme();
  const ThemeRecord* active = nullptr;
  for (const auto& theme : out.catalog.themes) {
    if (theme.light_scheme_id == out.configured_light_scheme_id &&
        !theme.is_user()) {
      active = &theme;
      break;
    }
  }
  if (!active) {
    active = out.catalog.Find("builtin:" + out.configured_light_scheme_id);
  }
  if (!active) {
    for (const auto& theme : out.catalog.themes) {
      if (theme.light_scheme_id == out.configured_light_scheme_id) {
        active = &theme;
        break;
      }
    }
  }
  if (!active) {
    active = out.catalog.DefaultBuiltIn();
  }
  if (!active) {
    error = "随包 weasel.yaml 中没有可用的内置配色";
    return false;
  }
  out.theme_id = active->identifier;
  out.theme_light_scheme_id = active->light_scheme_id;
  out.theme_dark_scheme_id = active->dark_scheme_id;
  out.independent_dark =
      !out.configured_dark_scheme_id.empty() &&
      out.configured_dark_scheme_id != active->dark_scheme_id;
  if (!out.independent_dark) {
    out.configured_dark_scheme_id = active->dark_scheme_id;
  }
  LoadStyleValues(style, out.style_values);
  int page_size = 5;
  std::string page_error;
  if (LoadDefaultPageSize(page_size, page_error)) {
    out.page_size = page_size;
  }
  return true;
}

bool AppearanceSession::LoadDefaults(AppearanceSnapshot& out,
                                     std::string& error) {
  if (!style_ || !style_->IsAvailable()) {
    error = "Rime levers 模块不可用";
    return false;
  }
  ThemeCatalog catalog = store_.LoadCatalog();
  AppendExternalSchemes(*style_, catalog);
  const ThemeRecord* fallback = catalog.DefaultBuiltIn();
  if (!fallback) {
    error = "随包 weasel.yaml 中没有可用的内置配色";
    return false;
  }
  out = AppearanceSnapshot();
  out.catalog = std::move(catalog);
  out.mode = AppearanceMode::System;
  out.theme_id = fallback->identifier;
  out.theme_light_scheme_id = fallback->light_scheme_id;
  out.theme_dark_scheme_id = fallback->dark_scheme_id;
  out.configured_light_scheme_id = fallback->light_scheme_id;
  out.configured_dark_scheme_id = fallback->dark_scheme_id;
  out.independent_dark = false;
  out.style_values = style_->LoadBaseStyleDefaults();
  out.page_size = 5;
  return true;
}

bool AppearanceSession::ApplyDraft(const AppearanceSnapshot& draft,
                                   std::string& error) {
  if (!style_ || !style_->IsAvailable()) {
    error = "Rime 样式设置不可用";
    return false;
  }
  const std::string weasel_custom = "weasel.custom.yaml";
  const std::string default_custom = "default.custom.yaml";
  std::string file_error;
  if (!EnsureUserConfigFile(L"weasel.custom.yaml", file_error) ||
      !EnsureUserConfigFile(L"default.custom.yaml", file_error)) {
    error = file_error;
    return false;
  }
  const std::filesystem::path weasel_path = WeaselUserDataPath() / weasel_custom;
  const std::filesystem::path default_path =
      WeaselUserDataPath() / default_custom;
  std::string weasel_backup;
  std::string default_backup;
  bool weasel_exists = false;
  bool default_exists = false;
  if (!ReadWholeFile(weasel_path, weasel_backup, weasel_exists, error) ||
      !ReadWholeFile(default_path, default_backup, default_exists, error)) {
    return false;
  }

  const ThemeCatalog disk_catalog = store_.LoadCatalog();
  ThemeCatalog catalog = disk_catalog;
  AppendExternalSchemes(*style_, catalog);
  const ThemeRecord* selected = catalog.Find(draft.theme_id);
  if (!selected) {
    error = "所选皮肤已不存在，请刷新后重试";
    return false;
  }
  if (selected->is_user()) {
    ThemeFileIdentity identity;
    std::string identity_error;
    if (!store_.CaptureUserThemeIdentity(*selected, identity, identity_error)) {
      error = "自定义皮肤已失效：" + selected->title +
              (identity_error.empty() ? std::string() : "（" +
                                                        identity_error + "）");
      return false;
    }
  }
  std::string dark_scheme_id = draft.configured_dark_scheme_id;
  if (!draft.independent_dark || dark_scheme_id.empty()) {
    dark_scheme_id = selected->dark_scheme_id;
  }

  UIStyleSettings fresh;
  if (!fresh.IsAvailable() || !fresh.Load()) {
    error = "无法加载外观配置";
    return false;
  }
  std::vector<ThemeRecord> users = disk_catalog.UserThemes();
  std::string reconcile_error;
  if (!ReconcileUserThemesInternal(fresh, users, nullptr, std::string(), false,
                                   {}, false, reconcile_error)) {
    error = reconcile_error;
    return false;
  }
  if (!fresh.SetCustomString("style/color_scheme", selected->light_scheme_id)) {
    error = "无法写入当前皮肤";
    return false;
  }
  if (!dark_scheme_id.empty() &&
      !fresh.SetCustomString("style/color_scheme_dark", dark_scheme_id)) {
    error = "无法写入暗色皮肤";
    return false;
  }

  const AppearanceSnapshot& baseline = snapshot_;
  bool layout_type_changed = false;
  for (const auto& entry : draft.style_values) {
    const auto old = baseline.style_values.find(entry.first);
    if (old != baseline.style_values.end() && old->second == entry.second) {
      continue;
    }
    if (!SetStyleKey(fresh, entry.first, entry.second, error)) {
      return false;
    }
    if (entry.first == "style/layout/type") {
      layout_type_changed = true;
    }
  }
  if (layout_type_changed) {
    if (!fresh.SetCustomBool("style/fullscreen", false) ||
        !fresh.SetCustomBool("style/vertical_text", false) ||
        !fresh.SetCustomString("style/text_orientation", "")) {
      error = "无法同步布局兼容设置";
      return false;
    }
  }
  if (!fresh.SaveSettings()) {
    std::string rollback_error;
    if (weasel_exists) {
      WriteWholeFileAtomic(weasel_path, weasel_backup, rollback_error);
    }
    error = "无法保存外观配置";
    return false;
  }

  const bool page_changed = draft.page_size != baseline.page_size;
  if (page_changed) {
    std::string page_error;
    if (!SaveDefaultPageSize(draft.page_size, page_error)) {
      std::string rollback_error;
      if (weasel_exists) {
        WriteWholeFileAtomic(weasel_path, weasel_backup, rollback_error);
      }
      error = page_error;
      return false;
    }
  }
  if (!SetRimeFlowAppearanceMode(static_cast<int>(draft.mode))) {
    std::string rollback_error;
    if (weasel_exists) {
      WriteWholeFileAtomic(weasel_path, weasel_backup, rollback_error);
    }
    if (page_changed && default_exists) {
      WriteWholeFileAtomic(default_path, default_backup, rollback_error);
    }
    error = "无法保存外观模式";
    return false;
  }
  snapshot_ = draft;
  return true;
}

bool AppearanceSession::RegisterUserThemes(std::string& error) {
  if (!style_ || !style_->IsAvailable()) {
    error = "Rime 样式设置不可用";
    return false;
  }
  const ThemeCatalog catalog = store_.LoadCatalog();
  const auto users = catalog.UserThemes();
  UIStyleSettings fresh;
  if (!fresh.IsAvailable() || !fresh.Load()) {
    error = "无法加载外观配置";
    return false;
  }
  if (!ReconcileUserThemes(fresh, users, nullptr, std::string(), false, {},
                           error)) {
    return false;
  }
  if (!style_->Load()) {
    error = "主题已写入，但重新读取配置失败";
    return false;
  }
  return true;
}

bool AppearanceSession::ReconcileAfterBatchDelete(
    const std::vector<ThemeRecord>& remaining_user_themes,
    const ThemeRecord* fallback,
    const std::string& dark_scheme_override,
    bool has_dark_override,
    const std::vector<std::string>& removed_scheme_ids,
    std::string& error) {
  UIStyleSettings fresh;
  if (!fresh.IsAvailable() || !fresh.Load()) {
    error = "无法加载外观配置";
    return false;
  }
  return ReconcileUserThemes(fresh, remaining_user_themes, fallback,
                             dark_scheme_override, has_dark_override,
                             removed_scheme_ids, error);
}

bool RunDeployment(std::string& error) {
  const std::filesystem::path exe_dir = WeaselSharedDataPath().parent_path();
  const std::filesystem::path deployer = exe_dir / L"RimeFlowDeployer.exe";
  std::filesystem::path actual = deployer;
  if (!std::filesystem::exists(actual)) {
    const std::filesystem::path weasel_deployer =
        exe_dir / L"WeaselDeployer.exe";
    if (std::filesystem::exists(weasel_deployer)) {
      actual = weasel_deployer;
    } else {
      actual = deployer;
    }
  }
  std::wstring command = L"\"" + actual.wstring() + L"\" /deploy";
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process = {};
  std::vector<wchar_t> buffer(command.begin(), command.end());
  buffer.push_back(L'\0');
  if (!CreateProcessW(actual.c_str(), buffer.data(), nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW, nullptr, exe_dir.c_str(), &startup,
                      &process)) {
    error = "无法启动部署进程";
    return false;
  }
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD exit_code = 1;
  GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (exit_code != 0) {
    error = "重新部署失败（退出码 " + std::to_string(exit_code) + "）";
    return false;
  }
  return true;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
