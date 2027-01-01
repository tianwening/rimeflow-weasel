#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "RimeFlowSettingsInternal.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace rimeflow {
namespace settings {

namespace {

constexpr int kSharedSidebarLogicalWidth = 200;

struct BridgeError {
  std::string message;
  explicit BridgeError(std::string text) : message(std::move(text)) {}
};

struct SharedSchemePayload {
  std::string back;
  std::string accent;
  std::string candidate_text;
  std::string selected_text;
  std::string border;
  int radius = 13;
  int border_height = 1;
  int border_width = 1;
  int font_point = 16;
};

struct SharedThemePayload {
  std::string title;
  SharedSchemePayload light;
  SharedSchemePayload dark;
};

int ClampInt(int value, int low, int high) {
  return std::max(low, std::min(high, value));
}

int StyleIntValue(const std::map<std::string, std::string>& values,
                  const std::string& key,
                  int fallback) {
  const auto found = values.find(key);
  if (found == values.end() || found->second.empty()) {
    return fallback;
  }
  char* end = nullptr;
  const long parsed = std::strtol(found->second.c_str(), &end, 10);
  if (end == found->second.c_str() || *end != '\0') {
    return fallback;
  }
  return static_cast<int>(parsed);
}

std::string StyleStringValue(const std::map<std::string, std::string>& values,
                             const std::string& key,
                             const std::string& fallback) {
  const auto found = values.find(key);
  return found == values.end() || found->second.empty() ? fallback
                                                        : found->second;
}

std::string TrimText(const std::string& value) {
  size_t begin = 0;
  while (begin < value.size() &&
         std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }
  size_t end = value.size();
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::string ColorHex(const ThemeColor& color) {
  char buffer[16] = {};
  std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", color.r, color.g,
                color.b);
  return buffer;
}

bool IsCssHex(const std::string& value) {
  if (value.size() != 7 || value[0] != '#') {
    return false;
  }
  for (size_t index = 1; index < value.size(); ++index) {
    if (std::isxdigit(static_cast<unsigned char>(value[index])) == 0) {
      return false;
    }
  }
  return true;
}

std::string CssColorToRime(const std::string& css, const std::string& format) {
  const uint32_t rgb =
      static_cast<uint32_t>(std::strtoul(css.c_str() + 1, nullptr, 16));
  const uint32_t red = (rgb >> 16) & 0xFF;
  const uint32_t green = (rgb >> 8) & 0xFF;
  const uint32_t blue = rgb & 0xFF;
  std::string normalized_format;
  normalized_format.reserve(format.size());
  for (const char ch : format) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    if (std::isspace(byte) == 0) {
      normalized_format.push_back(static_cast<char>(std::tolower(byte)));
    }
  }
  uint32_t packed = 0;
  if (normalized_format == "argb") {
    packed = 0xFF000000u | (red << 16) | (green << 8) | blue;
  } else if (normalized_format == "rgba") {
    packed = (red << 24) | (green << 16) | (blue << 8) | 0xFFu;
  } else {
    packed = 0xFF000000u | (blue << 16) | (green << 8) | red;
  }
  char buffer[16] = {};
  std::snprintf(buffer, sizeof(buffer), "0x%08X", packed);
  return buffer;
}

std::string PreviewFamily(const std::string& font) {
  std::string cleaned;
  cleaned.reserve(font.size());
  for (const char ch : font) {
    if (ch != '"' && ch != '\\') {
      cleaned.push_back(ch);
    }
  }
  return "\"" + cleaned + "\", \"Microsoft YaHei UI\", sans-serif";
}

const char* AppearanceModeName(AppearanceMode mode) {
  switch (mode) {
    case AppearanceMode::Light:
      return "light";
    case AppearanceMode::Dark:
      return "dark";
    case AppearanceMode::System:
    default:
      return "system";
  }
}

const char* OriginName(ThemeOrigin origin) {
  switch (origin) {
    case ThemeOrigin::User:
      return "user";
    case ThemeOrigin::ProtectedExternal:
      return "protectedExternal";
    case ThemeOrigin::BuiltIn:
    default:
      return "builtIn";
  }
}

json::Value BuildSchemeJson(
    const ThemeScheme& scheme,
    const std::map<std::string, std::string>& style_values) {
  const ThemePalette palette = ResolveThemePalette(scheme);
  // Windows keeps window metrics in the global style keys; every skin shows
  // the current window-wide values so the dialog never displays stale data.
  const int radius =
      ClampInt(StyleIntValue(style_values, "style/layout/corner_radius", 10),
               0, 24);
  const int border_height = ClampInt(
      StyleIntValue(style_values, "style/layout/shadow_offset_y", 4), 0, 8);
  const int border_width =
      ClampInt(StyleIntValue(style_values, "style/layout/border", 3), 0, 8);
  const int font_point =
      ClampInt(StyleIntValue(style_values, "style/font_point", 15), 12, 28);
  return json::Value(json::Value::Object{
      {"back", json::Value(ColorHex(palette.back))},
      {"accent", json::Value(ColorHex(palette.hilited_candidate_back))},
      {"candidateText", json::Value(ColorHex(palette.candidate_text))},
      {"selectedText", json::Value(ColorHex(palette.hilited_candidate_text))},
      {"border", json::Value(ColorHex(palette.border))},
      {"label", json::Value(ColorHex(palette.label))},
      {"comment", json::Value(ColorHex(palette.comment))},
      {"radius", json::Value(radius)},
      {"borderHeight", json::Value(border_height)},
      {"borderWidth", json::Value(border_width)},
      {"fontPoint", json::Value(font_point)},
  });
}

json::Value BuildStateValue(
    const AppearanceSnapshot& snapshot,
    const std::map<std::string, std::string>& style_values) {
  const std::string font_face =
      StyleStringValue(style_values, "style/font_face", "Microsoft YaHei UI");
  const int font_point =
      ClampInt(StyleIntValue(style_values, "style/font_point", 15), 12, 28);
  const int label_font_point = ClampInt(
      StyleIntValue(style_values, "style/label_font_point", font_point), 9, 22);
  const int comment_font_point = ClampInt(
      StyleIntValue(style_values, "style/comment_font_point", font_point), 9,
      22);

  static const char* kFonts[] = {
      "Microsoft YaHei UI", "Microsoft YaHei", "SimSun", "SimHei",
      "KaiTi",               "FangSong",        "Segoe UI", "Consolas",
      "Arial",               "Times New Roman"};
  json::Value::Array font_options;
  bool has_current_font = false;
  for (const char* font : kFonts) {
    if (font_face == font) {
      has_current_font = true;
    }
    font_options.push_back(json::Value(json::Value::Object{
        {"title", json::Value(font)},
        {"value", json::Value(font)},
        {"previewFamily", json::Value(PreviewFamily(font))},
    }));
  }
  if (!has_current_font) {
    font_options.push_back(json::Value(json::Value::Object{
        {"title", json::Value(font_face + "（当前）")},
        {"value", json::Value(font_face)},
        {"previewFamily", json::Value(PreviewFamily(font_face))},
    }));
  }

  json::Value::Array themes;
  for (const auto& theme : snapshot.catalog.themes) {
    themes.push_back(json::Value(json::Value::Object{
        {"id", json::Value(theme.identifier)},
        {"title", json::Value(theme.title)},
        {"detail", json::Value(theme.detail)},
        {"origin", json::Value(OriginName(theme.origin))},
        {"isUser", json::Value(theme.is_user())},
        {"light", BuildSchemeJson(theme.light, style_values)},
        {"dark", BuildSchemeJson(theme.dark, style_values)},
    }));
  }

  json::Value::Array issues;
  for (const auto& issue : snapshot.catalog.issues) {
    issues.push_back(json::Value(json::Value::Object{
        {"file", json::Value(issue.first)},
        {"message", json::Value(issue.second)},
    }));
  }

  const std::string layout =
      StyleStringValue(style_values, "style/layout/type", "horizontal")
              .rfind("vertical", 0) == 0
          ? "vertical"
          : "horizontal";
  const json::Value capabilities = json::Value(json::Value::Object{
      {"createTheme", json::Value(true)},
      {"editTheme", json::Value(true)},
      {"deleteTheme", json::Value(true)},
      {"batchManage", json::Value(true)},
      {"openFolder", json::Value(true)},
      {"advanced", json::Value(true)},
      {"trialPreview", json::Value(true)},
  });
  return json::Value(json::Value::Object{
      {"platform", json::Value("windows")},
      {"capabilities", capabilities},
      {"appearanceMode", json::Value(AppearanceModeName(snapshot.mode))},
      {"layout", json::Value(layout)},
      {"pageSize", json::Value(ClampInt(snapshot.page_size, 3, 9))},
      {"selectedThemeId", json::Value(snapshot.theme_id)},
      {"appliedThemeId", json::Value(snapshot.theme_id)},
      {"style", json::Value(json::Value::Object{
                    {"fontFace", json::Value(font_face)},
                    {"fontPoint", json::Value(font_point)},
                    {"labelFontPoint", json::Value(label_font_point)},
                    {"commentFontPoint", json::Value(comment_font_point)},
                    {"candidateFormat", json::Value(std::string())},
                    {"fontOptions", json::Value(font_options)},
                })},
      {"themes", json::Value(themes)},
      {"issues", json::Value(issues)},
  });
}

std::string RequireCssColor(const json::Value& value,
                            const char* key,
                            const char* label,
                            const char* field) {
  const std::string raw = value.get_string(key);
  if (!IsCssHex(raw)) {
    throw BridgeError(std::string(label) + "方案的「" + field +
                      "」不是有效颜色。");
  }
  return raw;
}

int RequireMetric(const json::Value& value,
                  const char* key,
                  const char* label,
                  const char* field,
                  int low,
                  int high) {
  const json::Value* found = value.get(key);
  if (!found || !found->is_number()) {
    throw BridgeError(std::string(label) + "方案的「" + field +
                      "」不是有效数值。");
  }
  const int64_t number = found->as_int(-1000000);
  if (number < low || number > high) {
    throw BridgeError(std::string(label) + "方案的「" + field + "」需在 " +
                      std::to_string(low) + "–" + std::to_string(high) +
                      " 之间。");
  }
  return static_cast<int>(number);
}

void ParseSchemePayload(const json::Value& value,
                        const char* label,
                        SharedSchemePayload& out) {
  out.back = RequireCssColor(value, "back", label, "背景色");
  out.accent = RequireCssColor(value, "accent", label, "选中背景");
  out.candidate_text =
      RequireCssColor(value, "candidateText", label, "候选文字");
  out.selected_text = RequireCssColor(value, "selectedText", label, "选中文字");
  out.border = RequireCssColor(value, "border", label, "边框颜色");
  out.radius = RequireMetric(value, "radius", label, "圆角", 0, 24);
  out.border_height =
      RequireMetric(value, "borderHeight", label, "边框高", 0, 8);
  out.border_width = RequireMetric(value, "borderWidth", label, "边框宽", 0, 8);
  out.font_point = RequireMetric(value, "fontPoint", label, "字号", 12, 28);
}

SharedThemePayload ParseThemePayload(const json::Value& params) {
  SharedThemePayload payload;
  payload.title = TrimText(params.get_string("title"));
  if (payload.title.empty()) {
    throw BridgeError("请输入皮肤名称。");
  }
  if (Utf8ToWide(payload.title).size() > 80) {
    throw BridgeError("皮肤名称不能超过 80 个字符。");
  }
  const json::Value* light = params.get("light");
  const json::Value* dark = params.get("dark");
  if (!light || !light->is_object() || !dark || !dark->is_object()) {
    throw BridgeError("皮肤配色数据无效。");
  }
  ParseSchemePayload(*light, "浅色", payload.light);
  ParseSchemePayload(*dark, "深色", payload.dark);
  return payload;
}

std::map<std::string, std::string> BuildColorUpdates(
    const SharedSchemePayload& payload,
    const ThemeScheme& source_scheme,
    const std::string& title) {
  const std::string format =
      StyleStringValue(source_scheme.values, "color_format", "abgr");
  std::map<std::string, std::string> updates;
  auto set_color = [&](const char* key, const std::string& css) {
    if (!IsCssHex(css)) {
      throw BridgeError("颜色值无效。");
    }
    updates[key] = CssColorToRime(css, format);
  };
  set_color("back_color", payload.back);
  set_color("hilited_candidate_back_color", payload.accent);
  set_color("candidate_text_color", payload.candidate_text);
  set_color("hilited_candidate_text_color", payload.selected_text);
  set_color("border_color", payload.border);
  updates["name"] = title;
  return updates;
}

void ApplyPendingMetrics(const SharedSchemePayload& light,
                         const SharedSchemePayload& dark,
                         const std::map<std::string, std::string>& current,
                         std::map<std::string, std::string>& pending) {
  const int current_radius =
      StyleIntValue(current, "style/layout/corner_radius", 10);
  const int current_border_height =
      StyleIntValue(current, "style/layout/shadow_offset_y", 4);
  const int current_border_width =
      StyleIntValue(current, "style/layout/border", 3);
  const int current_font_point =
      StyleIntValue(current, "style/font_point", 15);
  auto choose = [](int light_value, int dark_value, int base) {
    if (light_value != base) {
      return light_value;
    }
    if (dark_value != base) {
      return dark_value;
    }
    return light_value;
  };
  pending["style/layout/corner_radius"] = std::to_string(
      choose(light.radius, dark.radius, current_radius));
  pending["style/layout/shadow_offset_y"] =
      std::to_string(choose(light.border_height, dark.border_height,
                            current_border_height));
  pending["style/layout/border"] =
      std::to_string(choose(light.border_width, dark.border_width,
                            current_border_width));
  pending["style/font_point"] =
      std::to_string(choose(light.font_point, dark.font_point,
                            current_font_point));
}

}  // namespace

bool SettingsWindowImpl::ReloadSharedAppearance(std::string& error) {
  if (!appearance_initialized_ || !appearance_available_) {
    appearance_initialized_ = false;
    if (!EnsureAppearance(true)) {
      error =
          appearance_error_.empty() ? "无法加载外观设置" : appearance_error_;
      return false;
    }
  }
  if (!appearance_available_) {
    error = appearance_error_.empty() ? "无法加载外观设置" : appearance_error_;
    return false;
  }
  std::string reload_error;
  if (!appearance_.Reload(reload_error)) {
    error =
        reload_error.empty() ? "无法重新加载外观设置" : reload_error;
    return false;
  }
  draft_ = appearance_.snapshot();
  draft_dirty_ = false;
  appearance_error_.clear();
  return true;
}

std::map<std::string, std::string>
SettingsWindowImpl::SharedEffectiveStyleValues() const {
  std::map<std::string, std::string> values =
      appearance_.snapshot().style_values;
  for (const auto& entry : shared_pending_style_) {
    values[entry.first] = entry.second;
  }
  return values;
}

json::Value SettingsWindowImpl::BuildSharedSettingsStateValue() {
  return BuildStateValue(appearance_.snapshot(), SharedEffectiveStyleValues());
}

json::Value SettingsWindowImpl::BuildSharedDefaultsValue() {
  std::string error;
  if (!appearance_initialized_ || !appearance_available_) {
    appearance_initialized_ = false;
    if (!EnsureAppearance(true)) {
      throw BridgeError(appearance_error_.empty() ? "无法加载外观设置"
                                                  : appearance_error_);
    }
  }
  AppearanceSnapshot defaults;
  if (!appearance_.LoadDefaults(defaults, error)) {
    throw BridgeError(error.empty() ? "无法读取默认外观设置" : error);
  }
  const std::string font_face =
      StyleStringValue(defaults.style_values, "style/font_face",
                       "Microsoft YaHei UI");
  const int font_point =
      ClampInt(StyleIntValue(defaults.style_values, "style/font_point", 15),
               12, 28);
  return json::Value(json::Value::Object{
      {"appearanceMode", json::Value("system")},
      {"layout", json::Value("horizontal")},
      {"pageSize", json::Value(ClampInt(defaults.page_size, 3, 9))},
      {"themeId", json::Value(defaults.theme_id)},
      {"style", json::Value(json::Value::Object{
                    {"fontFace", json::Value(font_face)},
                    {"fontPoint", json::Value(font_point)},
                })},
  });
}

json::Value SettingsWindowImpl::SharedCreateTheme(const json::Value& params) {
  const SharedThemePayload payload = ParseThemePayload(params);
  std::string error;
  if (!ReloadSharedAppearance(error)) {
    throw BridgeError(error);
  }
  const std::string source_id = params.get_string("sourceThemeId");
  const ThemeRecord* source = appearance_.snapshot().catalog.Find(source_id);
  if (!source) {
    throw BridgeError("复制来源皮肤不存在，请刷新后重试。");
  }
  const auto light_updates =
      BuildColorUpdates(payload.light, source->light, payload.title);
  const auto dark_updates =
      BuildColorUpdates(payload.dark, source->dark, payload.title);
  ThemeRecord created;
  if (!appearance_.store().CreateThemeFromEdits(
          source, payload.title, light_updates, dark_updates, created,
          error)) {
    throw BridgeError(error.empty() ? "无法创建自定义皮肤" : error);
  }
  ApplyPendingMetrics(payload.light, payload.dark,
                      appearance_.snapshot().style_values,
                      shared_pending_style_);
  return json::Value(json::Value::Object{
      {"createdThemeId", json::Value(created.identifier)},
  });
}

json::Value SettingsWindowImpl::SharedUpdateTheme(const json::Value& params) {
  const SharedThemePayload payload = ParseThemePayload(params);
  std::string error;
  if (!ReloadSharedAppearance(error)) {
    throw BridgeError(error);
  }
  const std::string theme_id = params.get_string("themeId");
  const ThemeRecord* theme = appearance_.snapshot().catalog.Find(theme_id);
  if (!theme) {
    throw BridgeError("找不到要编辑的自定义皮肤。");
  }
  if (!theme->is_user()) {
    throw BridgeError("内置或外部配色为只读，不能直接修改。");
  }
  const auto light_updates =
      BuildColorUpdates(payload.light, theme->light, payload.title);
  const auto dark_updates =
      BuildColorUpdates(payload.dark, theme->dark, payload.title);
  ThemeRecord saved;
  if (!appearance_.store().SaveUserTheme(*theme, payload.title, light_updates,
                                         dark_updates, saved, error)) {
    throw BridgeError(error.empty() ? "无法保存自定义皮肤" : error);
  }
  ApplyPendingMetrics(payload.light, payload.dark,
                      appearance_.snapshot().style_values,
                      shared_pending_style_);
  return json::Value(json::Value::Object{
      {"updatedThemeId", json::Value(saved.identifier)},
  });
}

json::Value SettingsWindowImpl::SharedDeleteTheme(const json::Value& params) {
  std::string error;
  if (!ReloadSharedAppearance(error)) {
    throw BridgeError(error);
  }
  const std::string theme_id = params.get_string("themeId");
  const ThemeRecord* theme = appearance_.snapshot().catalog.Find(theme_id);
  if (!theme) {
    throw BridgeError("找不到要删除的自定义皮肤。");
  }
  if (!theme->is_user()) {
    throw BridgeError("内置配色为只读，不能删除。");
  }
  ThemeDeleteTarget target;
  target.theme = *theme;
  if (!appearance_.store().CaptureUserThemeIdentity(*theme, target.identity,
                                                    error)) {
    throw BridgeError(error.empty() ? "皮肤文件已变化，请刷新后重试" : error);
  }
  std::vector<ThemeDeleteTarget> targets;
  targets.push_back(target);
  if (!RunDeleteConfirmation(this, targets)) {
    return json::Value(json::Value::Object{
        {"cancelled", json::Value(true)},
    });
  }
  ExecuteThemeDelete(targets);
  std::string reload_error;
  appearance_.Reload(reload_error);
  draft_ = appearance_.snapshot();
  draft_dirty_ = false;
  shared_pending_style_.clear();
  if (!appearance_error_.empty()) {
    const std::string report = appearance_error_;
    appearance_error_.clear();
    throw BridgeError(report);
  }
  return json::Value(json::Value::Object{
      {"cancelled", json::Value(false)},
      {"state", BuildSharedSettingsStateValue()},
  });
}

void SettingsWindowImpl::StartSharedApply(const json::Value& params,
                                          int64_t id) {
  const json::Value* draft_in = params.get("draft");
  if (!draft_in || !draft_in->is_object()) {
    throw BridgeError("缺少外观草稿。");
  }
  std::string error;
  if (!ReloadSharedAppearance(error)) {
    throw BridgeError(error);
  }
  AppearanceSnapshot draft = appearance_.snapshot();

  const std::string mode = draft_in->get_string("appearanceMode");
  if (mode == "system") {
    draft.mode = AppearanceMode::System;
  } else if (mode == "light") {
    draft.mode = AppearanceMode::Light;
  } else if (mode == "dark") {
    draft.mode = AppearanceMode::Dark;
  } else {
    throw BridgeError("外观模式无效。");
  }
  const std::string layout = draft_in->get_string("layout");
  if (layout != "horizontal" && layout != "vertical") {
    throw BridgeError("候选排列无效。");
  }
  const int page_size =
      ClampInt(static_cast<int>(draft_in->get_int("pageSize", 7)), 3, 9);
  const std::string theme_id = draft_in->get_string("themeId");
  const ThemeRecord* theme = draft.catalog.Find(theme_id);
  if (!theme) {
    throw BridgeError("所选皮肤已不存在，请刷新后重试。");
  }
  if (theme->is_user()) {
    ThemeFileIdentity identity;
    std::string identity_error;
    if (!appearance_.store().CaptureUserThemeIdentity(*theme, identity,
                                                      identity_error)) {
      throw BridgeError(
          "自定义皮肤已失效：" + theme->title +
          (identity_error.empty() ? std::string()
                                  : "（" + identity_error + "）"));
    }
  }
  draft.theme_id = theme->identifier;
  draft.theme_light_scheme_id = theme->light_scheme_id;
  draft.theme_dark_scheme_id = theme->dark_scheme_id;
  if (!draft.independent_dark) {
    draft.configured_dark_scheme_id = theme->dark_scheme_id;
  }
  draft.configured_light_scheme_id = theme->light_scheme_id;

  const json::Value* style_in = draft_in->get("style");
  if (!style_in || !style_in->is_object()) {
    throw BridgeError("候选字体无效。");
  }
  const std::string font_face = TrimText(style_in->get_string("fontFace"));
  if (font_face.empty()) {
    throw BridgeError("候选字体无效。");
  }
  const int font_point =
      ClampInt(static_cast<int>(style_in->get_int("fontPoint", 16)), 12, 28);

  for (const auto& entry : shared_pending_style_) {
    if (entry.first == "style/font_point") {
      continue;
    }
    draft.style_values[entry.first] = entry.second;
  }
  draft.style_values["style/font_face"] = font_face;
  draft.style_values["style/font_point"] = std::to_string(font_point);
  draft.style_values["style/layout/type"] =
      layout == "vertical" ? "vertical" : "horizontal";
  draft.page_size = page_size;

  if (!appearance_.ApplyDraft(draft, error)) {
    throw BridgeError(error.empty() ? "应用外观设置失败" : error);
  }
  shared_pending_style_.clear();
  draft_dirty_ = false;
  draft_ = appearance_.snapshot();
  appearance_error_.clear();
  appearance_status_ = "正在重新部署候选窗…";

  SettingsWindowImpl* self = this;
  auto* result = new AppearanceApplyThreadResult();
  result->shared_request = true;
  result->request_id = id;
  BeginBackgroundOperation();
  try {
    std::thread([self, result]() {
      std::string deploy_error;
      result->ok = RunDeployment(deploy_error);
      result->error = deploy_error;
      result->status = result->ok ? "已应用" : "外观已保存，但重新部署失败";
      if (!PostSettingsAsyncResult(4, result)) {
        delete result;
      }
      self->EndBackgroundOperation();
    }).detach();
  } catch (...) {
    delete result;
    EndBackgroundOperation();
    throw;
  }
}

void SettingsWindowImpl::HandleSharedApplyResult(
    std::unique_ptr<AppearanceApplyThreadResult> result) {
  appearance_status_ = result->status;
  appearance_error_ = result->ok ? std::string() : result->error;
  if (result->ok) {
    const json::Value payload = json::Value(json::Value::Object{
        {"state", BuildSharedSettingsStateValue()},
    });
    SendSharedOk(result->request_id, payload.dump());
  } else {
    SendSharedError(
        result->request_id,
        "外观设置已保存，但重新部署失败：" +
            (result->error.empty() ? std::string("请重新部署或重启客户端")
                                   : result->error));
  }
}

void SettingsWindowImpl::SendSharedOk(int64_t id,
                                      const std::string& result_json) {
  if (!shared_webview_) {
    return;
  }
  const std::string envelope =
      "{\"id\":" + std::to_string(id) + ",\"ok\":true,\"result\":" +
      (result_json.empty() ? std::string("null") : result_json) + "}";
  shared_webview_->PostJson(envelope);
}

void SettingsWindowImpl::SendSharedError(int64_t id,
                                         const std::string& error) {
  if (!shared_webview_) {
    return;
  }
  const json::Value message(error);
  const std::string envelope = "{\"id\":" + std::to_string(id) +
                               ",\"ok\":false,\"error\":" + message.dump() +
                               "}";
  shared_webview_->PostJson(envelope);
}

void SettingsWindowImpl::HandleSharedSettingsMessage(
    const std::string& message_text) {
  json::Value message;
  if (!json::Value::parse(message_text, message) || !message.is_object()) {
    return;
  }
  const int64_t id = message.get_int("id", 0);
  const std::string method = message.get_string("method");
  if (method.empty()) {
    return;
  }
  const json::Value* params_ptr = message.get("params");
  const json::Value empty_params(json::Value::Object{});
  const json::Value& params =
      params_ptr && params_ptr->is_object() ? *params_ptr : empty_params;
  try {
    if (method == "getState") {
      std::string error;
      if (!ReloadSharedAppearance(error)) {
        throw BridgeError(error);
      }
      SendSharedOk(id, BuildSharedSettingsStateValue().dump());
    } else if (method == "getDefaults") {
      SendSharedOk(id, BuildSharedDefaultsValue().dump());
    } else if (method == "apply") {
      StartSharedApply(params, id);
    } else if (method == "createTheme") {
      SendSharedOk(id, SharedCreateTheme(params).dump());
    } else if (method == "updateTheme") {
      SendSharedOk(id, SharedUpdateTheme(params).dump());
    } else if (method == "deleteTheme") {
      SendSharedOk(id, SharedDeleteTheme(params).dump());
    } else if (method == "manageThemes") {
      SendSharedOk(id, "{\"opened\":true}");
      PostMessageW(hwnd_, kMsgSettingsSharedManager, 0, 0);
    } else if (method == "openFolder") {
      std::string error;
      if (!ReloadSharedAppearance(error)) {
        throw BridgeError(error);
      }
      OpenThemeFolder();
      if (!appearance_error_.empty()) {
        const std::string report = appearance_error_;
        appearance_error_.clear();
        throw BridgeError(report);
      }
      SendSharedOk(id, "{\"ok\":true}");
    } else if (method == "openAdvanced") {
      SendSharedOk(id, "{\"ok\":true}");
      EnterSharedAdvanced();
    } else {
      throw BridgeError("不支持的操作：" + method);
    }
  } catch (const BridgeError& error) {
    SendSharedError(id, error.message);
  } catch (const std::exception& error) {
    SendSharedError(id, error.what());
  } catch (...) {
    SendSharedError(id, "设置服务发生未知错误。");
  }
}

void SettingsWindowImpl::EnsureSharedSettingsWebView() {
  if (shared_webview_started_ || !hwnd_ || !content_hwnd_) {
    return;
  }
  shared_webview_started_ = true;
  auto host = std::make_shared<SharedSettingsWebView>(hwnd_);
  shared_webview_ = host;
  SettingsWindowImpl* self = this;
  const bool started = host->Start(
      [self](const std::string& message) {
        if (!self->destroying_) {
          self->HandleSharedSettingsMessage(message);
        }
      },
      [self]() {
        if (!self->destroying_) {
          self->OnSharedSettingsReady();
        }
      });
  if (!started) {
    shared_webview_.reset();
  }
}

bool SettingsWindowImpl::SharedSettingsReady() const {
  return shared_webview_ && shared_webview_->IsReady();
}

bool SettingsWindowImpl::IsSharedAppearanceActive() const {
  return SharedSettingsReady() && route_ == SettingsRoute::Appearance &&
         !advanced_view_;
}

void SettingsWindowImpl::UpdateSharedWebViewBounds() {
  if (!shared_webview_ || !hwnd_) {
    return;
  }
  RECT client = {};
  GetClientRect(hwnd_, &client);
  const int sidebar_w = S(kSharedSidebarLogicalWidth);
  RECT bounds = {sidebar_w, 0,
                 std::max(sidebar_w + 1, static_cast<int>(client.right)),
                 std::max(1, static_cast<int>(client.bottom))};
  shared_webview_->Resize(bounds);
}

void SettingsWindowImpl::UpdateSharedAppearanceSurface() {
  if (!shared_webview_ || !hwnd_ || !content_hwnd_) {
    return;
  }
  if (IsSharedAppearanceActive()) {
    RECT client = {};
    GetClientRect(hwnd_, &client);
    const int sidebar_w = S(kSharedSidebarLogicalWidth);
    RECT bounds = {sidebar_w, 0,
                   std::max(sidebar_w + 1, static_cast<int>(client.right)),
                   std::max(1, static_cast<int>(client.bottom))};
    ShowWindow(content_hwnd_, SW_HIDE);
    shared_webview_->Show(bounds);
  } else {
    shared_webview_->Hide();
    ShowWindow(content_hwnd_, SW_SHOW);
  }
}

void SettingsWindowImpl::OnSharedSettingsReady() {
  if (destroying_ || !hwnd_) {
    return;
  }
  UpdateSharedAppearanceSurface();
  if (!IsSharedAppearanceActive()) {
    return;
  }
  UpdateSharedWebViewBounds();
  if (shared_webview_) {
    shared_webview_->Focus();
  }
}

void SettingsWindowImpl::EnterSharedAdvanced() {
  if (!appearance_available_) {
    return;
  }
  draft_ = appearance_.snapshot();
  draft_dirty_ = false;
  appearance_error_.clear();
  advanced_view_ = true;
  advanced_tab_ = 0;
  scroll_y_ = 0;
  UpdateSharedAppearanceSurface();
  Relayout();
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
