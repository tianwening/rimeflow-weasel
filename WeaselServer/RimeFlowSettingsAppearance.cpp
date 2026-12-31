#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSettingsInternal.h"

#include <algorithm>
#include <commdlg.h>
#include <cstdlib>
#include <cwctype>
#include <shellapi.h>
#include <set>
#include <thread>
#include <windowsx.h>

#include <WeaselUtility.h>
#include <WeaselStyleKeys.h>

#pragma comment(lib, "comdlg32.lib")

namespace rimeflow {
namespace settings {

namespace {

const std::vector<std::wstring>& SystemFontNames() {
  static std::vector<std::wstring> fonts;
  if (!fonts.empty()) {
    return fonts;
  }
  const wchar_t* preferred[] = {
      L"Microsoft YaHei UI", L"Microsoft YaHei", L"SimSun", L"SimHei",
      L"KaiTi",               L"FangSong",       L"Segoe UI", L"Consolas",
      L"Arial",               L"Times New Roman"};
  for (const wchar_t* font : preferred) {
    fonts.emplace_back(font);
  }
  return fonts;
}

const std::vector<wchar_t*> kThemeColorKeys = {
    const_cast<wchar_t*>(L"back_color"),
    const_cast<wchar_t*>(L"shadow_color"),
    const_cast<wchar_t*>(L"prevpage_color"),
    const_cast<wchar_t*>(L"nextpage_color"),
    const_cast<wchar_t*>(L"text_color"),
    const_cast<wchar_t*>(L"candidate_text_color"),
    const_cast<wchar_t*>(L"candidate_back_color"),
    const_cast<wchar_t*>(L"border_color"),
    const_cast<wchar_t*>(L"candidate_border_color"),
    const_cast<wchar_t*>(L"candidate_shadow_color"),
    const_cast<wchar_t*>(L"label_color"),
    const_cast<wchar_t*>(L"comment_text_color"),
    const_cast<wchar_t*>(L"hilited_text_color"),
    const_cast<wchar_t*>(L"hilited_back_color"),
    const_cast<wchar_t*>(L"hilited_candidate_text_color"),
    const_cast<wchar_t*>(L"hilited_candidate_back_color"),
    const_cast<wchar_t*>(L"hilited_candidate_border_color"),
    const_cast<wchar_t*>(L"hilited_candidate_shadow_color"),
    const_cast<wchar_t*>(L"hilited_shadow_color"),
    const_cast<wchar_t*>(L"hilited_label_color"),
    const_cast<wchar_t*>(L"hilited_comment_text_color"),
    const_cast<wchar_t*>(L"hilited_mark_color"),
};

std::wstring ColorKeyLabel(const std::wstring& key) {
  static const std::map<std::wstring, const wchar_t*> names = {
      {L"back_color", L"面板背景"},
      {L"shadow_color", L"面板阴影"},
      {L"prevpage_color", L"上一页箭头"},
      {L"nextpage_color", L"下一页箭头"},
      {L"text_color", L"编码文字"},
      {L"candidate_text_color", L"候选文字"},
      {L"candidate_back_color", L"候选背景"},
      {L"border_color", L"边框颜色"},
      {L"candidate_border_color", L"候选边框"},
      {L"candidate_shadow_color", L"候选阴影"},
      {L"label_color", L"序号文字"},
      {L"comment_text_color", L"注解文字"},
      {L"hilited_text_color", L"高亮编码文字"},
      {L"hilited_back_color", L"高亮编码背景"},
      {L"hilited_candidate_text_color", L"高亮候选文字"},
      {L"hilited_candidate_back_color", L"高亮候选背景"},
      {L"hilited_candidate_border_color", L"高亮候选边框"},
      {L"hilited_candidate_shadow_color", L"高亮候选阴影"},
      {L"hilited_shadow_color", L"高亮阴影"},
      {L"hilited_label_color", L"高亮序号"},
      {L"hilited_comment_text_color", L"高亮注解"},
      {L"hilited_mark_color", L"高亮标记"},
  };
  auto it = names.find(key);
  return it == names.end() ? key : it->second;
}

const weasel::StyleKeyInfo* FindStyleKey(const std::string& key) {
  for (const auto& info : weasel::GetStyleKeys()) {
    if (key == info.key) {
      return &info;
    }
  }
  return nullptr;
}

std::string StyleValue(const std::map<std::string, std::string>& values,
                       const std::string& key,
                       const std::string& fallback = {}) {
  auto it = values.find(key);
  return it == values.end() ? fallback : it->second;
}

int StyleInt(const std::map<std::string, std::string>& values,
             const std::string& key,
             int fallback) {
  const std::string text = StyleValue(values, key);
  if (text.empty()) {
    return fallback;
  }
  char* end = nullptr;
  const long parsed = std::strtol(text.c_str(), &end, 10);
  return end == text.c_str() || *end != '\0' ? fallback
                                              : static_cast<int>(parsed);
}

bool StyleBool(const std::map<std::string, std::string>& values,
               const std::string& key,
               bool fallback = false) {
  const std::string text = StyleValue(values, key);
  if (text == "true") return true;
  if (text == "false") return false;
  return fallback;
}

std::vector<std::string> SplitValues(const std::string& text) {
  std::vector<std::string> result;
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = text.find('\n', start);
    result.push_back(text.substr(
        start, end == std::string::npos ? std::string::npos : end - start));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return result;
}

std::string SelectedValue(const Widget& widget, int selected,
                          const std::string& fallback_values = {}) {
  if (selected < 0 || selected >= static_cast<int>(widget.options.size())) {
    return {};
  }
  const std::string mapping =
      widget.auxiliary.empty() ? fallback_values : widget.auxiliary;
  if (!mapping.empty()) {
    const auto values = SplitValues(mapping);
    if (selected < static_cast<int>(values.size())) {
      return values[selected];
    }
  }
  return ui::Narrow(widget.options[selected]);
}

std::wstring PaletteTag(bool applied, bool preview, bool independent_dark) {
  if (applied && preview) return L"使用中 · 预览中";
  if (applied) return L"使用中";
  if (preview) return L"预览中";
  if (independent_dark) return L"独立深色引用";
  return {};
}

void DrawThemeDots(HDC hdc,
                   RECT rect,
                   const ThemeRecord& theme,
                   const ui::UiColors& colors,
                   int scale) {
  const ThemeColor light = ResolveThemePalette(theme.light).back;
  const ThemeColor dark = ResolveThemePalette(theme.dark).back;
  const int cx = (rect.left + rect.right) / 2;
  const int cy = (rect.top + rect.bottom) / 2;
  const int r = ui::Scale(9, scale);
  RECT left = {cx - r - ui::Scale(4, scale), cy - r, cx + r - ui::Scale(4, scale),
               cy + r};
  RECT right = {cx - r + ui::Scale(4, scale), cy - r,
                cx + r + ui::Scale(4, scale), cy + r};
  ui::FillRoundRect(hdc, left, r, RGB(light.r, light.g, light.b),
                    colors.hairline, 1);
  ui::FillRoundRect(hdc, right, r, RGB(dark.r, dark.g, dark.b), colors.hairline,
                    1);
}

std::wstring Lowercase(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value;
}

std::wstring CurrentAppliedLight(const AppearanceSnapshot& snapshot) {
  return ui::Widen(snapshot.configured_light_scheme_id);
}

}  // namespace

bool SettingsWindowImpl::EnsureAppearance(bool reload) {
  appearance_error_.clear();
  if (!appearance_initialized_) {
    std::string error;
    appearance_initialized_ = true;
    if (!appearance_.Initialize(error)) {
      appearance_available_ = false;
      appearance_error_ = error.empty() ? "无法加载外观设置" : error;
      return false;
    }
    appearance_available_ = true;
    RefreshAppearanceDraftFromSession(false);
    return true;
  }
  if (!appearance_available_) {
    appearance_initialized_ = false;
    return EnsureAppearance(true);
  }
  if (reload && !draft_dirty_) {
    std::string error;
    if (!appearance_.Reload(error)) {
      appearance_error_ = error.empty() ? "无法重新加载外观设置" : error;
      return false;
    }
    RefreshAppearanceDraftFromSession(false);
  }
  return true;
}

void SettingsWindowImpl::RefreshAppearanceDraftFromSession(bool keep_draft) {
  if (!appearance_available_) {
    return;
  }
  if (keep_draft) {
    // Catalog changes on disk must still be visible even if the user has a
    // pending style draft.
    ThemeCatalog latest = appearance_.store().LoadCatalog();
    for (const auto& theme : draft_.catalog.themes) {
      if (theme.origin == ThemeOrigin::ProtectedExternal &&
          !latest.Find(theme.identifier)) {
        latest.themes.push_back(theme);
      }
    }
    draft_.catalog = std::move(latest);
    return;
  }
  draft_ = appearance_.snapshot();
  draft_dirty_ = false;
}

const ThemeRecord* SettingsWindowImpl::CurrentTheme() const {
  return draft_.catalog.Find(draft_.theme_id);
}

void SettingsWindowImpl::SelectTheme(const std::string& identifier) {
  if (!appearance_available_) {
    return;
  }
  const ThemeRecord* theme = draft_.catalog.Find(identifier);
  if (!theme) {
    appearance_error_ = "所选皮肤已不存在，请刷新后重试";
    Relayout();
    return;
  }
  if (theme->is_user()) {
    ThemeFileIdentity identity;
    std::string error;
    if (!appearance_.store().CaptureUserThemeIdentity(*theme, identity, error)) {
      appearance_error_ = "自定义皮肤已失效：" + theme->title +
                          (error.empty() ? std::string() : "（" + error + "）");
      Relayout();
      return;
    }
  }
  draft_.theme_id = theme->identifier;
  draft_.theme_light_scheme_id = theme->light_scheme_id;
  draft_.theme_dark_scheme_id = theme->dark_scheme_id;
  if (!draft_.independent_dark) {
    draft_.configured_dark_scheme_id = theme->dark_scheme_id;
  }
  draft_.configured_light_scheme_id = theme->light_scheme_id;
  draft_dirty_ = true;
  appearance_error_.clear();
  appearance_status_.clear();
  Relayout();
}

void SettingsWindowImpl::CancelAppearance() {
  if (!appearance_available_) {
    return;
  }
  std::string error;
  if (!appearance_.Reload(error)) {
    appearance_error_ = error;
    Relayout();
    return;
  }
  draft_ = appearance_.snapshot();
  draft_dirty_ = false;
  appearance_error_.clear();
  appearance_status_ = "已取消未应用的更改";
  advanced_view_ = false;
  show_color_editor_ = false;
  Relayout();
}

void SettingsWindowImpl::RestoreAppearanceDefaults() {
  if (!appearance_available_) {
    return;
  }
  std::string error;
  AppearanceSnapshot defaults;
  if (!appearance_.LoadDefaults(defaults, error)) {
    appearance_error_ = error;
    Relayout();
    return;
  }
  draft_ = std::move(defaults);
  draft_dirty_ = true;
  appearance_error_.clear();
  appearance_status_ = "已载入默认值，点击“应用”后生效";
  Relayout();
}

void SettingsWindowImpl::CreateThemeFromCurrent() {
  if (!appearance_available_) {
    return;
  }
  const ThemeRecord* source = CurrentTheme();
  if (!source) {
    appearance_error_ = "当前没有可复制的皮肤";
    Relayout();
    return;
  }
  const std::string default_title = source->title + " 副本";
  std::wstring title_w;
  if (!PromptForText(this, L"新建自定义皮肤", L"复制当前皮肤的全部字段，内置皮肤不会被修改。",
                     ui::Widen(default_title), title_w)) {
    return;
  }
  const std::string title = ui::Narrow(title_w);
  if (title.empty() || title_w.size() > 80) {
    appearance_error_ = "皮肤名称不能为空且不能超过 80 个字符";
    Relayout();
    return;
  }
  ThemeRecord created;
  std::string error;
  if (!appearance_.store().CreateTheme(source, title, nullptr, nullptr, created,
                                       error)) {
    appearance_error_ = error;
    Relayout();
    return;
  }
  ThemeCatalog latest = appearance_.store().LoadCatalog();
  for (const auto& theme : draft_.catalog.themes) {
    if (theme.origin == ThemeOrigin::ProtectedExternal &&
        !latest.Find(theme.identifier)) {
      latest.themes.push_back(theme);
    }
  }
  draft_.catalog = std::move(latest);
  if (const ThemeRecord* record = draft_.catalog.Find(created.identifier)) {
    draft_.theme_id = record->identifier;
    draft_.theme_light_scheme_id = record->light_scheme_id;
    draft_.theme_dark_scheme_id = record->dark_scheme_id;
    if (!draft_.independent_dark) {
      draft_.configured_dark_scheme_id = record->dark_scheme_id;
    }
  }
  draft_dirty_ = true;
  appearance_error_.clear();
  appearance_status_ = "已创建“" + created.title + "”，应用后生效";
  Relayout();
}

void SettingsWindowImpl::RenameCurrentTheme() {
  if (!appearance_available_) {
    return;
  }
  const ThemeRecord* current = CurrentTheme();
  if (!current || !current->is_user()) {
    return;
  }
  std::wstring title;
  if (!PromptForText(this, L"重命名自定义皮肤", L"只修改皮肤名称，不会改变配色内容。",
                     ui::Widen(current->title), title)) {
    return;
  }
  const std::string narrow_title = ui::Narrow(title);
  if (narrow_title.empty() || title.size() > 80) {
    appearance_error_ = "皮肤名称不能为空且不能超过 80 个字符";
    Relayout();
    return;
  }
  ThemeRecord saved;
  std::string error;
  if (!appearance_.store().SaveUserTheme(*current, narrow_title, {}, {}, saved,
                                         error)) {
    appearance_error_ = error;
    Relayout();
    return;
  }
  ThemeCatalog latest = appearance_.store().LoadCatalog();
  for (const auto& theme : draft_.catalog.themes) {
    if (theme.origin == ThemeOrigin::ProtectedExternal &&
        !latest.Find(theme.identifier)) {
      latest.themes.push_back(theme);
    }
  }
  draft_.catalog = std::move(latest);
  appearance_error_.clear();
  appearance_status_ = "已重命名皮肤";
  Relayout();
}

void SettingsWindowImpl::OpenThemeFolder() {
  if (!appearance_available_) {
    return;
  }
  std::string error;
  std::filesystem::path directory;
  if (!appearance_.store().PrepareThemesDirectory(directory, error)) {
    appearance_error_ = error;
    Relayout();
    return;
  }
  ShellExecuteW(hwnd_, L"open", directory.c_str(), nullptr, nullptr,
                SW_SHOWNORMAL);
}

void SettingsWindowImpl::DeleteCurrentTheme() {
  if (!appearance_available_) {
    return;
  }
  const ThemeRecord* current = CurrentTheme();
  if (!current || !current->is_user()) {
    return;
  }
  ThemeDeleteTarget target;
  target.theme = *current;
  std::string error;
  if (!appearance_.store().CaptureUserThemeIdentity(*current, target.identity,
                                                     error)) {
    appearance_error_ = "皮肤文件已变化，请刷新后重试：" + error;
    Relayout();
    return;
  }
  ConfirmDeleteThemes({target}, SettingsRoute::Appearance);
}

void SettingsWindowImpl::ApplyThemeColorChange(const std::string& key,
                                               const std::string& value,
                                               bool dark,
                                               bool pick_color) {
  ThemeRecord* theme = nullptr;
  for (auto& item : draft_.catalog.themes) {
    if (item.identifier == draft_.theme_id) {
      theme = &item;
      break;
    }
  }
  if (!theme || !theme->is_user()) {
    return;
  }
  ThemeScheme& scheme = dark ? theme->dark : theme->light;
  const std::string format =
      StyleValue(scheme.values, "color_format", "abgr");
  std::string normalized = value;
  if (pick_color) {
    ThemeColor current;
    if (!ParseThemeColor(value, format, current)) {
      current = {0, 0, 0, 255};
    }
    CHOOSECOLORW chooser = {};
    chooser.lStructSize = sizeof(chooser);
    chooser.hwndOwner = hwnd_;
    chooser.rgbResult = RGB(current.r, current.g, current.b);
    chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
    COLORREF custom[16] = {};
    chooser.lpCustColors = custom;
    if (!ChooseColorW(&chooser)) {
      return;
    }
    const ThemeColor chosen{GetRValue(chooser.rgbResult),
                            GetGValue(chooser.rgbResult),
                            GetBValue(chooser.rgbResult), 255};
    char css[16] = {};
    sprintf_s(css, sizeof(css), "#%02X%02X%02X", chosen.r, chosen.g, chosen.b);
    normalized = NormalizeThemeColor(css, format);
  }
  scheme.values[key] = normalized;
  draft_dirty_ = true;
  appearance_error_.clear();
  Relayout();
}

void SettingsWindowImpl::DrawPreview(HDC hdc, RECT rect, bool large) {
  const ThemeRecord* theme = CurrentTheme();
  if (!theme) {
    return;
  }
  const ThemeScheme& scheme = dark_ ? theme->dark : theme->light;
  const ThemePalette palette = ResolveThemePalette(scheme);
  const ui::UiColors colors = Colors();
  const COLORREF back = RGB(palette.back.r, palette.back.g, palette.back.b);
  const COLORREF text = RGB(palette.text.r, palette.text.g, palette.text.b);
  const COLORREF border = RGB(palette.border.r, palette.border.g, palette.border.b);
  const COLORREF hilite_back = RGB(palette.hilited_candidate_back.r,
                                   palette.hilited_candidate_back.g,
                                   palette.hilited_candidate_back.b);
  const COLORREF hilite_text = RGB(palette.hilited_candidate_text.r,
                                   palette.hilited_candidate_text.g,
                                   palette.hilited_candidate_text.b);
  const COLORREF candidate_text =
      RGB(palette.candidate_text.r, palette.candidate_text.g,
          palette.candidate_text.b);
  const COLORREF label_color =
      RGB(palette.label.r, palette.label.g, palette.label.b);

  const int radius = std::max(0, StyleInt(draft_.style_values,
                                         "style/layout/corner_radius", 10));
  const int border_width =
      std::max(0, StyleInt(draft_.style_values, "style/layout/border", 0));
  ui::FillRoundRect(hdc, rect, S(radius), back,
                    border_width > 0 ? border : colors.hairline,
                    std::max(1, S(border_width)));
  const int text_h = std::max(S(12), S(StyleInt(
                                     draft_.style_values, "style/font_point", 15)));
  RECT preedit = {rect.left + S(18), rect.top + S(12), rect.right - S(18),
                  rect.top + S(12) + text_h + S(6)};
  ui::Text(hdc, L"xing yun", preedit, text_h, text,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  const int underline_y = preedit.bottom - S(2);
  ui::FillRectColor(hdc, {preedit.left, underline_y,
                          preedit.left + S(68), underline_y + S(2)},
                    colors.accent);

  const std::vector<std::wstring> candidates = {
      L"1 行云", L"2 幸运", L"3 星云", L"4 行运",
      L"5 星运", L"6 星陨", L"7 兴云"};
  const bool vertical =
      StyleValue(draft_.style_values, "style/layout/type", "horizontal")
          .rfind("vertical", 0) == 0;
  const int spacing =
      std::max(0, StyleInt(draft_.style_values, "style/layout/candidate_spacing", 6));
  const int hilite_radius =
      std::max(0, StyleInt(draft_.style_values,
                           "style/layout/hilited_corner_radius", 6));
  int x = rect.left + S(18);
  int y = preedit.bottom + S(8);
  if (!large && vertical) {
    const int max_height =
        std::max(S(20), static_cast<int>(rect.bottom) - y - S(8));
    const int item_h = std::min(S(28), max_height / 7);
    for (size_t i = 0; i < candidates.size(); ++i) {
      const RECT row = {x, y + static_cast<int>(i) * (item_h + S(3)),
                        std::min(static_cast<int>(rect.right) - S(12),
                                 x + S(220)),
                        y + static_cast<int>(i) * (item_h + S(3)) + item_h};
      if (i == 0) {
        ui::FillRoundRect(hdc, row, S(hilite_radius), hilite_back, hilite_back,
                          1);
      }
      ui::Text(hdc, candidates[i], row, std::max(S(11), text_h - S(2)),
               i == 0 ? hilite_text : candidate_text,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
  } else {
    int current_x = x;
    const int item_h = std::max(S(22), text_h + S(8));
    for (size_t i = 0; i < candidates.size(); ++i) {
      const int width = S(64 + static_cast<int>(candidates[i].size() * 7));
      if (i > 0 && current_x + width > rect.right - S(10)) {
        break;
      }
      RECT row = {current_x, y, current_x + width, y + item_h};
      if (i == 0) {
        ui::FillRoundRect(hdc, row, S(hilite_radius), hilite_back, hilite_back,
                          1);
      }
      ui::Text(hdc, candidates[i], row, std::max(S(11), text_h - S(2)),
               i == 0 ? hilite_text : candidate_text,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      current_x += width + S(spacing);
    }
  }
  RECT caption = {rect.left + S(12), rect.bottom - S(24), rect.right - S(12),
                  rect.bottom - S(4)};
  ui::Text(hdc,
           ui::Widen(draft_.catalog.Find(draft_.theme_id)
                         ? draft_.catalog.Find(draft_.theme_id)->title
                         : std::string()),
           caption, S(10), colors.secondary,
           DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
}

void SettingsWindowImpl::BuildAppearancePage(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const int logical_client_width = MulDiv(client_w_, 96, static_cast<int>(dpi_));
  if (!appearance_available_) {
    Round({x, y, x + width, y + 120}, 12, colors.card, colors.hairline, 1);
    Label(ui::Widen(appearance_error_), {x + 20, y + 20, x + width - 20, y + 96},
          13, colors.destructive, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    if (AddButton("appearance:retry", L"重试", {x + 20, y + 94, x + 110, y + 122},
                  WidgetStyle::Ghost, L"重试")
            .kind == WidgetKind::Button) {
    }
    y += 134;
    return;
  }

  // Header theme mode control.
  const std::wstring modes[3] = {L"跟随系统", L"浅色", L"深色"};
  const int mode_selected = static_cast<int>(draft_.mode);
  const int mode_w = 88;
  int mx = logical_client_width - 32 - mode_w * 3;
  for (int i = 0; i < 3; ++i) {
    AddSegment("appearance:mode", i, modes[i],
               {mx + i * mode_w, 22, mx + (i + 1) * mode_w, 52},
               mode_selected == i, i == 0, i == 2, false, true);
  }

  if (!appearance_error_.empty()) {
    Round({x, y, x + width, y + 42}, 9, colors.card, colors.destructive, 1);
    Label(ui::Widen(appearance_error_), {x + 14, y + 4, x + width - 14, y + 38},
          12, colors.destructive, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                   DT_END_ELLIPSIS);
    y += 50;
  }

  // Live preview card.
  const int preview_height = preview_large_ ? 244 : 188;
  Round({x, y, x + width, y + preview_height}, 12, colors.preview_bg,
        colors.hairline, 1);
  Label(L"◉ 实时预览", {x + 16, y + 10, x + 180, y + 32}, 11,
        colors.secondary);
  AddButton("appearance:large-preview",
            preview_large_ ? L"收起预览" : L"放大查看",
            {x + width - 96, y + 8, x + width - 12, y + 34}, WidgetStyle::Link,
            preview_large_ ? L"收起预览" : L"放大查看");
  preview_rect_ = MapRect(
      this, {x + 18, y + 36, x + width - 18, y + preview_height - 14}, false);
  has_preview_ = true;
  y += preview_height + 16;

  // Skin header and actions.
  Label(L"皮肤", {x, y, x + 100, y + 28}, 14, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  int action_right = x + width;
  const bool user_selected = CurrentTheme() && CurrentTheme()->is_user();
  if (!draft_.catalog.UserThemes().empty()) {
    AddButton("theme:batch", L"批量管理", {action_right - 82, y, action_right, y + 28},
              WidgetStyle::Link, L"批量管理");
    action_right -= 88;
  }
  AddButton("theme:copy", L"复制当前皮肤",
            {action_right - 108, y, action_right, y + 28}, WidgetStyle::Link,
            L"复制当前皮肤");
  action_right -= 114;
  if (user_selected) {
    AddButton("theme:rename", L"重命名", {action_right - 58, y, action_right, y + 28},
              WidgetStyle::Link, L"重命名");
    action_right -= 64;
    AddButton("theme:delete", L"删除当前皮肤",
              {action_right - 44, y, action_right, y + 28}, WidgetStyle::Link,
              L"删除");
    action_right -= 50;
  }
  AddButton("theme:folder", L"打开主题目录",
            {action_right - 32, y, action_right, y + 28}, WidgetStyle::Ghost,
            L"⋯");
  y += 36;

  const int card_gap = 10;
  const int cols = width >= 700 ? 6 : (width >= 520 ? 5 : 3);
  const int card_w = (width - card_gap * (cols - 1)) / cols;
  const int card_h = 88;
  const int total_cards =
      static_cast<int>(draft_.catalog.themes.size()) + 1;
  const int rows = (total_cards + cols - 1) / cols;
  for (int index = 0; index < total_cards; ++index) {
    const int col = index % cols;
    const int row = index / cols;
    RECT cell = {x + col * (card_w + card_gap), y + row * (card_h + card_gap),
                 x + col * (card_w + card_gap) + card_w,
                 y + row * (card_h + card_gap) + card_h};
    if (index < static_cast<int>(draft_.catalog.themes.size())) {
      const ThemeRecord& theme = draft_.catalog.themes[index];
      const std::wstring accessible =
          ui::Widen(theme.title) +
          (theme.identifier == draft_.theme_id ? L"，已选择" : L"") +
          (theme.identifier == appearance_.snapshot().theme_id
               ? L"，当前已应用"
               : L"");
      Widget& card =
          AddButton("theme:select:" + theme.identifier, accessible, cell,
                    WidgetStyle::ThemeCard, ui::Widen(theme.title), {},
                    theme.identifier == draft_.theme_id, false, theme.identifier);
      card.marked = theme.identifier == appearance_.snapshot().theme_id;
    } else {
      AddButton("theme:create", L"新建自定义皮肤", cell, WidgetStyle::AddCard,
                L"自定义");
    }
  }
  y += rows * (card_h + card_gap) + 4;
  const ThemeRecord* selected = CurrentTheme();
  Label(selected ? L"当前选择：" + ui::Widen(selected->title)
                 : L"未找到可用皮肤",
        {x, y, x + width - 120, y + 26}, 11, colors.secondary,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  if (selected && selected->is_user()) {
    AddButton("theme:colors", L"编辑配色",
              {x + width - 104, y, x + width, y + 28}, WidgetStyle::Link,
              L"编辑配色");
  }
  y += 34;

  // Common candidate-window settings.
  const int quick_h = 180;
  Round({x, y, x + width, y + quick_h}, 12, colors.card, colors.hairline, 1);
  Label(L"候选窗", {x + 16, y + 12, x + 180, y + 36}, 13, colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  AddButton("appearance:advanced", L"高级设置",
            {x + width - 108, y + 10, x + width - 16, y + 38},
            WidgetStyle::Link, L"高级设置 >");
  Line(x + 16, x + width - 16, y + 46, colors.hairline);
  Label(L"候选排列", {x + 16, y + 50, x + 180, y + 82}, 13, colors.text);
  const bool vertical =
      StyleValue(draft_.style_values, "style/layout/type", "horizontal")
          .rfind("vertical", 0) == 0;
  AddSegment("appearance:layout", 0, L"横向",
             {x + width - 144, y + 54, x + width - 80, y + 82}, !vertical,
             true, false);
  AddSegment("appearance:layout", 1, L"竖向",
             {x + width - 78, y + 54, x + width - 16, y + 82}, vertical, false,
             true);
  Line(x + 16, x + width - 16, y + 90, colors.hairline);
  Label(L"每页候选数", {x + 16, y + 96, x + 180, y + 130}, 13, colors.text);
  AddEdit("page_size", L"每页候选数", std::to_wstring(draft_.page_size),
          {x + width - 88, y + 97, x + width - 16, y + 127});
  Line(x + 16, x + width - 16, y + 134, colors.hairline);
  Label(L"候选字体", {x + 16, y + 140, x + 110, y + 174}, 13, colors.text);
  std::vector<std::wstring> fonts = SystemFontNames();
  const std::string current_font =
      StyleValue(draft_.style_values, "style/font_face", "Microsoft YaHei UI");
  const std::wstring current_font_w = ui::Widen(current_font);
  if (std::find(fonts.begin(), fonts.end(), current_font_w) == fonts.end()) {
    fonts.insert(fonts.begin(), current_font_w);
  }
  const int font_index = static_cast<int>(
      std::find(fonts.begin(), fonts.end(), current_font_w) - fonts.begin());
  AddCombo("stylecombo:style/font_face", L"候选字体", fonts, font_index,
           {x + width - 188, y + 140, x + width - 88, y + 172});
  AddEdit("style:style/font_point", L"候选字号",
          ui::Widen(StyleValue(draft_.style_values, "style/font_point", "15")),
          {x + width - 82, y + 141, x + width - 16, y + 171});
  Label(L"pt", {x + width - 14, y + 142, x + width, y + 170}, 11,
        colors.secondary);
  y += quick_h + 18;
}

void SettingsWindowImpl::BuildAppearanceAdvanced(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const int logical_client_width = MulDiv(client_w_, 96, static_cast<int>(dpi_));
  if (!appearance_available_) {
    Label(ui::Widen(appearance_error_), {x, y, x + width, y + 80}, 13,
          colors.destructive, DT_LEFT | DT_WORDBREAK);
    return;
  }

  const std::wstring modes[3] = {L"跟随系统", L"浅色", L"深色"};
  const int mode_w = 88;
  int mx = logical_client_width - 32 - mode_w * 3;
  for (int i = 0; i < 3; ++i) {
    AddSegment("appearance:mode", i, modes[i],
               {mx + i * mode_w, 22, mx + (i + 1) * mode_w, 52},
               static_cast<int>(draft_.mode) == i, i == 0, i == 2, false, true);
  }

  if (!appearance_error_.empty()) {
    Round({x, y, x + width, y + 40}, 9, colors.card, colors.destructive, 1);
    Label(ui::Widen(appearance_error_), {x + 14, y + 4, x + width - 14, y + 36},
          12, colors.destructive, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                   DT_END_ELLIPSIS);
    y += 48;
  }

  // Persistent preview across all advanced tabs.
  const int preview_h = preview_large_ ? 244 : 180;
  Round({x, y, x + width, y + preview_h}, 12, colors.preview_bg,
        colors.hairline, 1);
  Label(L"◉ 实时预览", {x + 16, y + 10, x + 180, y + 32}, 11,
        colors.secondary);
  AddButton("appearance:large-preview",
            preview_large_ ? L"收起预览" : L"放大查看",
            {x + width - 96, y + 8, x + width - 12, y + 34}, WidgetStyle::Link,
            preview_large_ ? L"收起预览" : L"放大查看");
  preview_rect_ = MapRect(
      this, {x + 18, y + 36, x + width - 18, y + preview_h - 14}, false);
  has_preview_ = true;
  y += preview_h + 14;

  const std::wstring tab_labels[4] = {L"文字与格式", L"排列与间距", L"边框与效果",
                                      L"显示与行为"};
  const int tab_w = width / 4;
  for (int i = 0; i < 4; ++i) {
    AddButton("appearance:tab:" + std::to_string(i), tab_labels[i],
              {x + i * tab_w, y, x + (i + 1) * tab_w, y + 38},
              WidgetStyle::Tab, tab_labels[i], {}, advanced_tab_ == i);
  }
  y += 42;
  Line(x, x + width, y, colors.hairline);
  y += 16;

  auto enum_row = [&](int row_y,
                      const std::wstring& label_text,
                      const std::string& key,
                      const std::string& fallback,
                      int right_inset = 16,
                      int combo_width = 250) {
    Label(label_text, {x + 16, row_y, x + width - combo_width - 32, row_y + 44},
          13, colors.text);
    const weasel::StyleKeyInfo* info = FindStyleKey(key);
    std::vector<std::wstring> options;
    std::string mapping;
    int selected = 0;
    const std::string current = StyleValue(draft_.style_values, key, fallback);
    if (info && info->choices && info->choice_count > 0) {
      for (size_t i = 0; i < info->choice_count; ++i) {
        const weasel::StyleChoice& choice = info->choices[i];
        if (!mapping.empty()) mapping += '\n';
        mapping += choice.value;
        const char* localized =
            English() ? choice.label.en : choice.label.zh_hans;
        options.push_back(ui::Widen(localized ? localized : choice.value));
        if (current == choice.value) {
          selected = static_cast<int>(i);
        }
      }
    } else {
      options.push_back(ui::Widen(current));
      mapping = current;
    }
    AddCombo("stylecombo:" + key, label_text, options, selected,
             {x + width - right_inset - combo_width, row_y + 6,
              x + width - right_inset, row_y + 38},
             mapping);
  };

  auto row_panel = [&](int panel_h) {
    Round({x, y, x + width, y + panel_h}, 12, colors.card, colors.hairline, 1);
  };
  auto edit_row = [&](int row_y,
                      const std::wstring& label_text,
                      const std::string& key,
                      const std::string& fallback,
                      const std::wstring& unit = {},
                      int width_default = 170) {
    Label(label_text, {x + 16, row_y, x + width - width_default - 32,
                       row_y + 44},
          13, colors.text);
    const int edit_right = x + width - (unit.empty() ? 16 : 42);
    AddEdit("style:" + key, label_text,
            ui::Widen(StyleValue(draft_.style_values, key, fallback)),
            {edit_right - width_default, row_y + 7, edit_right, row_y + 37});
    if (!unit.empty()) {
      Label(unit, {edit_right + 6, row_y + 7, x + width - 12, row_y + 37}, 11,
            colors.secondary);
    }
    Line(x + 16, x + width - 16, row_y + 45, colors.hairline);
  };

  auto toggle_row = [&](int row_y,
                        const std::wstring& label_text,
                        const std::string& key,
                        const std::wstring& sublabel = {}) {
    const bool on = StyleBool(draft_.style_values, key, false);
    AddToggle("togglestyle:" + key, label_text, sublabel,
              {x + 4, row_y, x + width - 4, row_y + 46}, on);
  };

  auto pair_row = [&](int row_y,
                      const std::wstring& left_label,
                      const std::string& left_key,
                      const std::wstring& right_label,
                      const std::string& right_key,
                      const std::wstring& left_unit = {},
                      const std::wstring& right_unit = {}) {
    const int half = (width - 32) / 2;
    const int left_x = x + 16;
    const int right_x = x + width / 2 + 8;
    Label(left_label, {left_x, row_y, left_x + half - 76, row_y + 42}, 12,
          colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    Label(right_label, {right_x, row_y, right_x + half - 76, row_y + 42}, 12,
          colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    AddEdit("style:" + left_key, left_label,
            ui::Widen(StyleValue(draft_.style_values, left_key, "0")),
            {left_x + half - 76, row_y + 7, left_x + half, row_y + 35});
    AddEdit("style:" + right_key, right_label,
            ui::Widen(StyleValue(draft_.style_values, right_key, "0")),
            {right_x + half - 76, row_y + 7, right_x + half, row_y + 35});
    Line(x + 16, x + width - 16, row_y + 42, colors.hairline);
  };

  if (advanced_tab_ == 0) {
    row_panel(178);
    Label(L"文字与字体", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row = y + 38;
    for (int i = 0; i < 3; ++i) {
      const wchar_t* labels[3] = {L"候选字体", L"序号字体", L"注解字体"};
      const char* font_keys[3] = {"style/font_face", "style/label_font_face",
                                  "style/comment_font_face"};
      const char* point_keys[3] = {"style/font_point",
                                   "style/label_font_point",
                                   "style/comment_font_point"};
      Label(labels[i], {x + 16, row, x + 165, row + 42}, 13, colors.text);
      std::vector<std::wstring> fonts = SystemFontNames();
      const std::wstring current =
          ui::Widen(StyleValue(draft_.style_values, font_keys[i],
                               "Microsoft YaHei UI"));
      if (std::find(fonts.begin(), fonts.end(), current) == fonts.end()) {
        fonts.insert(fonts.begin(), current);
      }
      const int index = static_cast<int>(
          std::find(fonts.begin(), fonts.end(), current) - fonts.begin());
      AddCombo(std::string("fontcombo:") + font_keys[i], labels[i], fonts,
               index, {x + width - 294, row + 6, x + width - 104, row + 38});
      AddEdit(std::string("style:") + point_keys[i], labels[i],
              ui::Widen(StyleValue(draft_.style_values, point_keys[i], "15")),
              {x + width - 96, row + 7, x + width - 44, row + 37});
      Label(L"pt", {x + width - 36, row + 7, x + width - 12, row + 37}, 11,
            colors.secondary);
      Line(x + 16, x + width - 16, row + 43, colors.hairline);
      row += 44;
    }
    y += 184;

    row_panel(4 * 46 + 16);
    Label(L"格式与渲染", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row2 = y + 40;
    edit_row(row2, L"序号格式", "style/label_format", "%s.", {}, 250);
    row2 += 46;
    edit_row(row2, L"标记文本", "style/mark_text", "●", {}, 250);
    row2 += 46;
    edit_row(row2, L"候选缩写长度", "style/candidate_abbreviate_length", "0",
             {}, 120);
    row2 += 46;
    enum_row(row2, L"字体渲染", "style/antialias_mode", "default", 16, 250);
    y += 4 * 46 + 20;
  } else if (advanced_tab_ == 1) {
    row_panel(3 * 46 + 16);
    Label(L"布局", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row = y + 38;
    enum_row(row, L"布局方向", "style/layout/type", "horizontal", 16, 300);
    row += 46;
    enum_row(row, L"对齐方式", "style/layout/align_type", "bottom", 16, 300);
    row += 46;
    Label(L"每页候选数", {x + 16, row, x + 180, row + 44}, 13, colors.text);
    AddEdit("page_size", L"每页候选数", std::to_wstring(draft_.page_size),
            {x + width - 112, row + 7, x + width - 42, row + 37});
    Label(L"个", {x + width - 36, row + 7, x + width - 12, row + 37}, 11,
          colors.secondary);
    y += 3 * 46 + 20;

    row_panel(9 * 46 + 16);
    Label(L"间距与边距", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row2 = y + 40;
    edit_row(row2, L"左右边距", "style/layout/margin_x", "6", L"px", 150);
    row2 += 46;
    edit_row(row2, L"上下边距", "style/layout/margin_y", "6", L"px", 150);
    row2 += 46;
    edit_row(row2, L"编码与候选间距", "style/layout/spacing", "6", L"px",
             150);
    row2 += 46;
    edit_row(row2, L"候选间距", "style/layout/candidate_spacing", "6",
             L"px", 150);
    row2 += 46;
    edit_row(row2, L"高亮间距", "style/layout/hilite_spacing", "4", L"px",
             150);
    row2 += 46;
    edit_row(row2, L"高亮水平内边距", "style/layout/hilite_padding_x", "4",
             L"px", 150);
    row2 += 46;
    edit_row(row2, L"高亮垂直内边距", "style/layout/hilite_padding_y", "4",
             L"px", 150);
    row2 += 46;
    edit_row(row2, L"基线偏移", "style/layout/baseline", "0", L"%", 150);
    row2 += 46;
    edit_row(row2, L"行距百分比", "style/layout/linespacing", "100", L"%",
             150);
    y += 9 * 46 + 20;

    row_panel(4 * 46 + 16);
    Label(L"竖排与全屏选项", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row3 = y + 38;
    toggle_row(row3, L"竖直自动换向", "style/vertical_auto_reverse");
    row3 += 46;
    toggle_row(row3, L"竖排从左到右", "style/vertical_text_left_to_right");
    row3 += 46;
    toggle_row(row3, L"竖排自动换行", "style/vertical_text_with_wrap");
    row3 += 46;
    toggle_row(row3, L"竖直从右到左", "style/vertical_right_to_left");
    y += 4 * 46 + 20;
  } else if (advanced_tab_ == 2) {
    row_panel(5 * 50 + 18);
    Label(L"圆角、边框与阴影", {x + 16, y + 10, x + 260, y + 32}, 12,
          colors.secondary);
    int row = y + 38;
    pair_row(row, L"面板圆角", "style/layout/corner_radius", L"选中圆角",
             "style/layout/hilited_corner_radius");
    row += 50;
    pair_row(row, L"边框宽度", "style/layout/border", L"阴影半径",
             "style/layout/shadow_radius");
    row += 50;
    pair_row(row, L"阴影水平偏移", "style/layout/shadow_offset_x",
             L"阴影垂直偏移", "style/layout/shadow_offset_y");
    row += 50;
    pair_row(row, L"最小宽度", "style/layout/min_width", L"最大宽度",
             "style/layout/max_width");
    row += 50;
    pair_row(row, L"最小高度", "style/layout/min_height", L"最大高度",
             "style/layout/max_height");
    y += 5 * 50 + 22;
    Label(L"数值单位为逻辑像素；留空或非法值会在应用时给出提示并保留草稿。",
          {x + 4, y, x + width, y + 24}, 11, colors.secondary);
    y += 30;
  } else {
    row_panel(8 * 46 + 16);
    Label(L"显示与交互", {x + 16, y + 10, x + 220, y + 32}, 12,
          colors.secondary);
    int row = y + 38;
    enum_row(row, L"编码显示方式", "style/preedit_type", "composition", 16,
             250);
    row += 46;
    toggle_row(row, L"内联编码", "style/inline_preedit",
               L"在输入位置显示编码。");
    row += 46;
    enum_row(row, L"悬停效果", "style/hover_type", "none", 16, 250);
    row += 46;
    toggle_row(row, L"滚轮翻页", "style/paging_on_scroll");
    row += 46;
    toggle_row(row, L"点击截屏", "style/click_to_capture");
    row += 46;
    toggle_row(row, L"显示托盘图标", "style/display_tray_icon");
    row += 46;
    toggle_row(row, L"英文提示跟随光标", "style/ascii_tip_follow_cursor");
    row += 46;
    toggle_row(row, L"增强定位", "style/enhanced_position");
    y += 8 * 46 + 20;

    // Independent dark color scheme selection.
    row_panel(130);
    Label(L"暗色配色", {x + 16, y + 12, x + 220, y + 34}, 12,
          colors.secondary);
    toggle_row(y + 40, L"使用独立暗色配色", "unused",
               L"关闭时使用当前皮肤自带的深色方案。");
    // Replace the generic toggle with a dedicated command.
    if (!widgets_.empty()) {
      widgets_.back().command = "appearance:toggle-independent-dark";
      widgets_.back().checked = draft_.independent_dark;
    }
    if (draft_.independent_dark) {
      std::vector<std::wstring> options;
      std::string mapping;
      int selected = 0;
      int index = 0;
      for (const auto& theme : draft_.catalog.themes) {
        if (!mapping.empty()) mapping += '\n';
        mapping += theme.dark_scheme_id;
        options.push_back(ui::Widen(theme.title) + L" · " +
                          ui::Widen(theme.dark_scheme_id));
        if (theme.dark_scheme_id == draft_.configured_dark_scheme_id) {
          selected = index;
        }
        ++index;
      }
      AddCombo("darkthemecombo", L"暗色配色方案", options, selected,
               {x + 16, y + 86, x + width - 16, y + 118}, mapping);
    }
    y += 138;

    const ThemeRecord* theme = CurrentTheme();
    if (theme && theme->is_user()) {
      AddButton("theme:colors", L"编辑浅色与深色配色",
                {x, y, x + 260, y + 34}, WidgetStyle::Ghost,
                show_color_editor_ ? L"收起配色编辑" : L"编辑配色字段");
      AddButton("theme:folder", L"打开主题目录",
                {x + 272, y, x + 430, y + 34}, WidgetStyle::Ghost,
                L"打开主题目录");
      y += 44;
      if (show_color_editor_) {
        BuildThemeColorEditor(x, width, y);
      }
    } else {
      Label(L"内置与外部皮肤为只读；复制为自定义皮肤后可编辑全部颜色字段。",
            {x, y, x + width, y + 30}, 11, colors.secondary,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      y += 36;
    }
  }
}

void SettingsWindowImpl::BuildThemeColorEditor(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const ThemeRecord* theme = CurrentTheme();
  if (!theme || !theme->is_user()) {
    return;
  }
  const ThemeScheme& scheme = color_editor_dark_ ? theme->dark : theme->light;
  const int panel_height = 92 + static_cast<int>(kThemeColorKeys.size()) * 44 + 18;
  Round({x, y, x + width, y + panel_height}, 12, colors.card, colors.hairline, 1);
  Label(color_editor_dark_ ? L"深色配色字段" : L"浅色配色字段",
        {x + 16, y + 10, x + 240, y + 34}, 13, colors.card == colors.window
                                                ? colors.text
                                                : colors.text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  AddSegment("theme:colors", 0, L"浅色",
             {x + width - 202, y + 10, x + width - 138, y + 38},
             !color_editor_dark_, true, false);
  // The command prefix above generates theme:colors:0/1; normalize below.
  if (widgets_.size() >= 1) {
    widgets_[widgets_.size() - 1].command = "theme:colors:light";
  }
  AddSegment("theme:colors", 1, L"深色",
             {x + width - 136, y + 10, x + width - 72, y + 38},
             color_editor_dark_, false, true);
  if (widgets_.size() >= 1) {
    widgets_[widgets_.size() - 1].command = "theme:colors:dark";
  }
  const std::string format = StyleValue(scheme.values, "color_format", "abgr");
  const std::vector<std::wstring> format_options = {L"ABGR（Rime 默认）", L"ARGB",
                                                    L"RGBA"};
  int format_index = format == "argb" ? 1 : (format == "rgba" ? 2 : 0);
  AddCombo("theme:color-format", L"颜色格式", format_options, format_index,
           {x + width - 258, y + 8, x + width - 74, y + 38});
  Label(L"十六进制值支持 #RRGGBB；系统取色会写回当前主题文件的对应字段，未知扩展字段会原样保留。",
        {x + 16, y + 46, x + width - 16, y + 72}, 11, colors.secondary,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  int row = y + 78;
  for (const wchar_t* key : kThemeColorKeys) {
    const std::wstring key_w = key;
    const std::string key_s = ui::Narrow(key_w);
    const std::string value = StyleValue(scheme.values, key_s);
    Label(ColorKeyLabel(key_w), {x + 16, row, x + width - 280, row + 36}, 12,
          colors.text);
    AddEdit(std::string("themecolor:") + (color_editor_dark_ ? "dark:" : "light:") +
                key_s,
            ColorKeyLabel(key_w), ui::Widen(value),
            {x + width - 252, row + 4, x + width - 72, row + 34});
    ThemeColor parsed;
    std::string swatch = "#808080";
    if (ParseThemeColor(value, format, parsed)) {
      char css[16] = {};
      sprintf_s(css, sizeof(css), "#%02X%02X%02X", parsed.r, parsed.g,
                parsed.b);
      swatch = css;
    }
    AddButton(std::string("theme:color:") +
                  (color_editor_dark_ ? "dark:" : "light:") + key_s,
              ColorKeyLabel(key_w) + L"，选择颜色",
              {x + width - 64, row + 4, x + width - 16, row + 34},
              WidgetStyle::Swatch, {}, {}, false, false, swatch);
    row += 44;
  }
  y += panel_height + 16;
}

void SettingsWindowImpl::EditNumberStyle(const std::string& key,
                                         const std::wstring& value) {
  draft_.style_values[key] = ui::Narrow(value);
  draft_dirty_ = true;
}

void SettingsWindowImpl::ApplyAppearance() {
  if (!appearance_available_) {
    return;
  }
  const ThemeRecord* selected = CurrentTheme();
  if (!selected) {
    appearance_error_ = "所选皮肤已不存在，请刷新后重试";
    Relayout();
    return;
  }
  // Persist any edits made in the inline color editor before applying the
  // selected theme. Unknown extension fields remain untouched in YAML.
  if (selected->is_user()) {
    ThemeCatalog disk = appearance_.store().LoadCatalog();
    const ThemeRecord* original = disk.Find(selected->identifier);
    if (!original) {
      appearance_error_ = "皮肤文件已失效，请刷新后重试";
      Relayout();
      return;
    }
    std::map<std::string, std::string> light_updates;
    std::map<std::string, std::string> dark_updates;
    for (const auto& entry : selected->light.values) {
      auto it = original->light.values.find(entry.first);
      if (it == original->light.values.end() || it->second != entry.second) {
        light_updates[entry.first] = entry.second;
      }
    }
    for (const auto& entry : selected->dark.values) {
      auto it = original->dark.values.find(entry.first);
      if (it == original->dark.values.end() || it->second != entry.second) {
        dark_updates[entry.first] = entry.second;
      }
    }
    if (!light_updates.empty() || !dark_updates.empty()) {
      ThemeRecord saved;
      std::string save_error;
      if (!appearance_.store().SaveUserTheme(*original, selected->title,
                                             light_updates, dark_updates, saved,
                                             save_error)) {
        appearance_error_ = save_error.empty() ? "无法保存肤色字段" : save_error;
        Relayout();
        return;
      }
    }
  }
  std::string error;
  if (!appearance_.ApplyDraft(draft_, error)) {
    appearance_error_ = error.empty() ? "应用外观设置失败" : error;
    Relayout();
    return;
  }
  draft_dirty_ = false;
  draft_ = appearance_.snapshot();
  appearance_error_.clear();
  appearance_status_ = "正在重新部署候选窗…";
  Relayout();

  SettingsWindowImpl* self = this;
  auto* result = new AppearanceApplyThreadResult();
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

void SettingsWindowImpl::OpenBatchDeleteManager() {
  // Implemented below the appearance page in this translation unit.
  std::set<std::string> initial_selection;
  std::vector<ThemeDeleteTarget> targets;
  for (;;) {
    targets.clear();
    if (!RunThemeBatchManager(this, initial_selection, targets)) {
      Relayout();
      return;
    }
    if (!RunDeleteConfirmation(this, targets)) {
      initial_selection.clear();
      for (const auto& target : targets) {
        initial_selection.insert(target.theme.identifier);
      }
      continue;
    }
    ExecuteThemeDelete(targets);
    return;
  }
}

void SettingsWindowImpl::ConfirmDeleteThemes(
    const std::vector<ThemeDeleteTarget>& targets,
    SettingsRoute return_route) {
  (void)return_route;
  if (targets.empty()) {
    return;
  }
  if (RunDeleteConfirmation(this, targets)) {
    ExecuteThemeDelete(targets);
  } else {
    Relayout();
  }
}

void SettingsWindowImpl::ExecuteThemeDelete(
    const std::vector<ThemeDeleteTarget>& targets) {
  if (!appearance_available_ || targets.empty()) {
    return;
  }
  const std::string applied_light =
      appearance_.snapshot().configured_light_scheme_id;
  const std::string applied_dark =
      appearance_.snapshot().configured_dark_scheme_id;
  const std::string preview_id = draft_.theme_id;
  const ThemeReconcileHandler reconcile =
      [this](const std::vector<ThemeRecord>& remaining, const ThemeRecord* fallback,
             const std::string& dark_override, bool has_dark_override,
             const std::vector<std::string>& removed, std::string& error) {
        return appearance_.ReconcileAfterBatchDelete(
            remaining, fallback, dark_override, has_dark_override, removed, error);
      };
  const std::function<bool()> reload = [this]() {
    std::string error;
    return appearance_.Reload(error);
  };
  ThemeBatchDeleteResult result = appearance_.store().ExecuteBatchDelete(
      targets, applied_light, applied_dark, preview_id, reconcile, reload);

  std::string reload_error;
  if (!appearance_.Reload(reload_error)) {
    appearance_error_ = reload_error.empty() ? "重新读取外观配置失败" : reload_error;
  }
  const AppearanceSnapshot applied_now = appearance_.snapshot();
  ThemeCatalog latest = appearance_.store().LoadCatalog();
  for (const auto& old : draft_.catalog.themes) {
    if (old.origin == ThemeOrigin::ProtectedExternal && !latest.Find(old.identifier)) {
      latest.themes.push_back(old);
    }
  }
  draft_.catalog = std::move(latest);

  std::set<std::string> deleted_ids;
  for (const auto& deleted : result.deleted) {
    deleted_ids.insert(deleted.identifier);
  }
  if (deleted_ids.count(draft_.theme_id) ||
      !draft_.catalog.Find(draft_.theme_id)) {
    const ThemeRecord* replacement = draft_.catalog.Find(applied_now.theme_id);
    if (!replacement) {
      replacement = draft_.catalog.DefaultBuiltIn();
    }
    if (replacement) {
      draft_.theme_id = replacement->identifier;
      draft_.theme_light_scheme_id = replacement->light_scheme_id;
      draft_.theme_dark_scheme_id = replacement->dark_scheme_id;
      if (!draft_.independent_dark ||
          deleted_ids.count(draft_.configured_dark_scheme_id)) {
        draft_.independent_dark = false;
        draft_.configured_dark_scheme_id = replacement->dark_scheme_id;
      }
    }
  }
  if (result.has_fallback) {
    // The applied light scheme was deleted and fell back to the built-in
    // default. If no preview was pending, the draft follows that fallback.
    if (!draft_.catalog.Find(draft_.theme_id)) {
      draft_.theme_id = result.fallback.identifier;
    }
  }
  // Preserve draft style edits and unrelated page settings. Recomputed dirty
  // state compares only persisted appearance fields.
  const bool style_different =
      draft_.style_values != applied_now.style_values ||
      draft_.page_size != applied_now.page_size ||
      draft_.mode != applied_now.mode ||
      draft_.theme_id != applied_now.theme_id ||
      draft_.configured_dark_scheme_id !=
          applied_now.configured_dark_scheme_id ||
      draft_.independent_dark != applied_now.independent_dark;
  draft_dirty_ = style_different;
  if (draft_.theme_id == applied_now.theme_id) {
    const ThemeRecord* current = CurrentTheme();
    if (current) {
      draft_.theme_light_scheme_id = current->light_scheme_id;
      draft_.theme_dark_scheme_id = current->dark_scheme_id;
    }
  }

  std::string report;
  if (!result.deleted.empty()) {
    report = "已删除 " + std::to_string(result.deleted.size()) + " 个自定义皮肤";
  }
  if (!result.failures.empty()) {
    if (!report.empty()) report += "；";
    report += std::to_string(result.failures.size()) + " 个删除失败：";
    for (size_t i = 0; i < result.failures.size(); ++i) {
      if (i > 0) report += "、";
      report += result.failures[i].title + "（" + result.failures[i].reason + "）";
    }
  }
  if (!result.configuration_error.empty()) {
    if (!report.empty()) report += "；";
    report += result.configuration_error;
  }
  if (result.reload_failed || !reload_error.empty()) {
    if (!report.empty()) report += "；";
    report += "配置已更新但重新读取失败，请重新打开设置或检查用户配置";
  }
  if (report.empty()) {
    report = "未选择可删除的自定义皮肤";
  }
  appearance_status_ = report;
  appearance_error_ =
      (!result.failures.empty() || !result.configuration_error.empty() ||
       result.reload_failed || !reload_error.empty())
          ? report
          : std::string();
  if (!result.failures.empty()) {
    std::set<std::string> retry_ids;
    for (const auto& failure : result.failures) {
      retry_ids.insert(failure.identifier);
    }
    std::vector<ThemeDeleteTarget> retry_targets;
    if (RunThemeBatchManager(this, std::move(retry_ids), retry_targets) &&
        !retry_targets.empty()) {
      ConfirmDeleteThemes(retry_targets, SettingsRoute::Appearance);
      return;
    }
  }
  Relayout();
}

namespace {

void CenterModalOnOwner(HWND hwnd, HWND owner) {
  RECT target = {0, 0, 0, 0};
  if (owner && IsWindow(owner)) {
    GetWindowRect(owner, &target);
  } else {
    GetWindowRect(GetDesktopWindow(), &target);
  }
  RECT self = {};
  GetWindowRect(hwnd, &self);
  const int width = self.right - self.left;
  const int height = self.bottom - self.top;
  const int x = target.left + (target.right - target.left - width) / 2;
  const int y = target.top + (target.bottom - target.top - height) / 2;
  SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

void RunModalWindow(HWND hwnd, HWND owner) {
  EnableWindow(owner, FALSE);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  MSG message = {};
  while (IsWindow(hwnd) && GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
      PostMessageW(hwnd, WM_CLOSE, 0, 0);
      continue;
    }
    if (!IsDialogMessageW(hwnd, &message)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }
  EnableWindow(owner, TRUE);
  SetForegroundWindow(owner);
}

struct PromptState {
  HWND hwnd = nullptr;
  HWND edit = nullptr;
  HWND ok = nullptr;
  HWND cancel = nullptr;
  SettingsWindowImpl* owner = nullptr;
  bool accepted = false;
};

LRESULT CALLBACK PromptProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto* state = reinterpret_cast<PromptState*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    state = reinterpret_cast<PromptState*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    state->hwnd = hwnd;
  }
  if (!state) {
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  switch (message) {
    case WM_CREATE: {
      const int dpi = static_cast<int>(
          state->owner ? state->owner->dpi_ : 96);
      auto s = [dpi](int value) { return MulDiv(value, dpi, 96); };
      RECT client = {};
      GetClientRect(hwnd, &client);
      HWND desc = CreateWindowExW(
          0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
          s(20), s(18), client.right - s(40), s(42), hwnd, nullptr,
          GetModuleHandleW(nullptr), nullptr);
      state->edit = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"EDIT", L"",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, s(20), s(66),
          client.right - s(40), s(31), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(1001)),
          GetModuleHandleW(nullptr), nullptr);
      state->cancel = CreateWindowExW(
          0, L"BUTTON", L"取消",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, s(20), s(118),
          s(88), s(31), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)),
          GetModuleHandleW(nullptr), nullptr);
      state->ok = CreateWindowExW(
          0, L"BUTTON", L"确定",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
          client.right - s(108), s(118), s(88), s(31), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)),
          GetModuleHandleW(nullptr), nullptr);
      if (state->owner && state->owner->body_font_) {
        for (HWND control : {desc, state->edit, state->ok, state->cancel}) {
          SendMessageW(control, WM_SETFONT,
                       reinterpret_cast<WPARAM>(state->owner->body_font_), TRUE);
        }
      }
      return 0;
    }
    case WM_COMMAND:
      if (LOWORD(wparam) == IDOK) {
        wchar_t buffer[512] = {};
        GetWindowTextW(state->edit, buffer, _countof(buffer));
        SetWindowTextW(hwnd, buffer);
        state->accepted = true;
        DestroyWindow(hwnd);
        return 0;
      }
      if (LOWORD(wparam) == IDCANCEL) {
        DestroyWindow(hwnd);
        return 0;
      }
      break;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool PromptForTextImpl(HWND owner,
                       HINSTANCE instance,
                       const std::wstring& title,
                       const std::wstring& description,
                       const std::wstring& initial,
                       std::wstring& result,
                       SettingsWindowImpl* settings) {
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW cls = {};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = PromptProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"RimeFlowSettingsTextPrompt";
    RegisterClassExW(&cls);
    registered = true;
  }
  const int dpi = static_cast<int>(settings ? settings->dpi_ : 96);
  auto s = [dpi](int value) { return MulDiv(value, dpi, 96); };
  PromptState state;
  state.owner = settings;
  RECT rect = {0, 0, s(460), s(190)};
  AdjustWindowRectEx(&rect, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, 0);
  HWND hwnd = CreateWindowExW(
      0, L"RimeFlowSettingsTextPrompt", title.c_str(),
      WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, rect.right - rect.left,
      rect.bottom - rect.top, owner, nullptr, instance, &state);
  if (!hwnd) {
    return false;
  }
  SetWindowTextW(GetDlgItem(hwnd, 1001), initial.c_str());
  // Update description static (it is the only STATIC child).
  EnumChildWindows(
      hwnd,
      [](HWND child, LPARAM param) -> BOOL {
        wchar_t cls[32] = {};
        GetClassNameW(child, cls, _countof(cls));
        if (_wcsicmp(cls, L"STATIC") == 0) {
          SetWindowTextW(child, reinterpret_cast<LPCWSTR>(param));
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(description.c_str()));
  CenterModalOnOwner(hwnd, owner);
  EnableWindow(owner, FALSE);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  SetFocus(GetDlgItem(hwnd, 1001));
  SendMessageW(GetDlgItem(hwnd, 1001), EM_SETSEL, 0, -1);
  MSG message = {};
  while (IsWindow(hwnd) && GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) {
      PostMessageW(hwnd, WM_CLOSE, 0, 0);
      continue;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN &&
        GetFocus() == state.edit) {
      SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
      continue;
    }
    if (!IsDialogMessageW(hwnd, &message)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }
  EnableWindow(owner, TRUE);
  SetForegroundWindow(owner);
  if (state.accepted) {
    wchar_t buffer[512] = {};
    GetWindowTextW(state.edit, buffer, _countof(buffer));
    result = buffer;
    return true;
  }
  return false;
}

}  // namespace

bool PromptForText(SettingsWindowImpl* owner,
                   const std::wstring& title,
                   const std::wstring& description,
                   const std::wstring& initial,
                   std::wstring& result) {
  return PromptForTextImpl(owner ? owner->hwnd() : nullptr, owner->instance_,
                           title, description, initial, result, owner);
}

namespace {

struct ThemeBatchState {
  SettingsWindowImpl* owner = nullptr;
  HWND hwnd = nullptr;
  std::vector<ThemeRecord> themes;
  std::set<std::string> selected;
  std::vector<ThemeDeleteTarget> accepted_targets;
  int focus_index = 0;
  int scroll = 0;
  int content_height = 0;
  int row_height = 64;
  int gap = 10;
  std::vector<RECT> row_rects;
  RECT select_rect = {};
  RECT done_rect = {};
  RECT delete_rect = {};
  RECT close_rect = {};
  RECT content_rect = {};
};

int BatchFocusCount(const ThemeBatchState& state) {
  return static_cast<int>(state.themes.size()) + 3;
}

bool BatchAllSelected(const ThemeBatchState& state) {
  return !state.themes.empty() &&
         state.selected.size() == state.themes.size();
}

void BatchToggleAll(ThemeBatchState& state) {
  if (BatchAllSelected(state)) {
    state.selected.clear();
  } else {
    for (const auto& theme : state.themes) state.selected.insert(theme.identifier);
  }
}

void BatchEnsureFocusVisible(ThemeBatchState& state) {
  if (state.focus_index <= 0 ||
      state.focus_index > static_cast<int>(state.themes.size())) {
    return;
  }
  const RECT row = state.row_rects[static_cast<size_t>(state.focus_index - 1)];
  if (row.top < state.content_rect.top) {
    state.scroll -= state.content_rect.top - row.top + 8;
  } else if (row.bottom > state.content_rect.bottom) {
    state.scroll += row.bottom - state.content_rect.bottom + 8;
  }
  state.scroll = std::max(0, state.scroll);
  const int max_scroll = std::max(
      0, state.content_height -
             static_cast<int>(state.content_rect.bottom - state.content_rect.top));
  state.scroll = std::min(state.scroll, max_scroll);
  InvalidateRect(state.hwnd, nullptr, FALSE);
}

void BatchActivate(SettingsWindowImpl* owner, ThemeBatchState& state,
                   int index) {
  if (index == 0) {
    BatchToggleAll(state);
  } else if (index >= 1 && index <= static_cast<int>(state.themes.size())) {
    const std::string& id = state.themes[static_cast<size_t>(index - 1)].identifier;
    if (state.selected.count(id)) {
      state.selected.erase(id);
    } else {
      state.selected.insert(id);
    }
  } else if (index == static_cast<int>(state.themes.size()) + 1) {
    DestroyWindow(state.hwnd);
    return;
  } else if (index == static_cast<int>(state.themes.size()) + 2) {
    if (state.selected.empty()) {
      return;
    }
    // Re-read the catalog and re-verify stable identities at commit time.
    ThemeCatalog latest = owner->appearance_.store().LoadCatalog();
    std::vector<ThemeDeleteTarget> targets;
    for (const std::string& id : state.selected) {
      const ThemeRecord* current = latest.Find(id);
      if (!current || !current->is_user()) {
        MessageBoxW(owner->hwnd(),
                    L"皮肤列表已发生变化，请刷新后重新选择。", L"无法删除",
                    MB_OK | MB_ICONWARNING);
        state.selected.erase(id);
        InvalidateRect(state.hwnd, nullptr, FALSE);
        return;
      }
      ThemeDeleteTarget target;
      target.theme = *current;
      std::string error;
      if (!owner->appearance_.store().CaptureUserThemeIdentity(
              *current, target.identity, error)) {
        MessageBoxW(owner->hwnd(),
                    L"皮肤文件已失效或被替换，请刷新后重试。", L"无法删除",
                    MB_OK | MB_ICONWARNING);
        InvalidateRect(state.hwnd, nullptr, FALSE);
        return;
      }
      targets.push_back(std::move(target));
    }
    // The owner shows the confirmation dialog after this manager closes so
    // cancelling that dialog can reopen the manager with this selection.
    state.accepted_targets = std::move(targets);
    DestroyWindow(state.hwnd);
    return;
  }
  InvalidateRect(state.hwnd, nullptr, FALSE);
}

void BatchPaint(ThemeBatchState& state, HDC hdc) {
  SettingsWindowImpl* owner = state.owner;
  const ui::UiColors colors = owner->Colors();
  RECT client = {};
  GetClientRect(state.hwnd, &client);
  auto s = [owner](int value) { return owner->S(value); };
  ui::FillRectColor(hdc, client, colors.window);

  state.close_rect = {client.right - s(42), s(18), client.right - s(16),
                      s(44)};
  ui::Text(hdc, L"管理自定义皮肤", {s(24), s(18), client.right - s(56), s(48)},
           s(18), colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
           FW_SEMIBOLD);
  ui::Text(hdc, L"×", state.close_rect, s(18), colors.secondary,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE);

  state.select_rect = {s(24), s(58), s(44), s(78)};
  const bool all = BatchAllSelected(state);
  int tri = 0;
  if (!state.selected.empty()) tri = all ? 1 : 2;
  ui::TriCheckbox(hdc, state.select_rect, tri, true, colors);
  ui::Text(hdc, L"全选", {s(52), s(50), s(130), s(86)}, s(12), colors.text);
  const std::wstring count =
      L"已选 " + std::to_wstring(state.selected.size()) + L" / " +
      std::to_wstring(state.themes.size());
  ui::Text(hdc, count, {s(160), s(50), client.right - s(24), s(86)}, s(11),
           colors.secondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
  ui::Hairline(hdc, s(24), client.right - s(24), s(88), colors.hairline);

  state.content_rect = {s(24), s(96), client.right - s(24),
                        client.bottom - s(82)};
  const int content_width =
      static_cast<int>(state.content_rect.right - state.content_rect.left);
  const int columns = content_width >= s(520) ? 2 : 1;
  const int card_width =
      (content_width - (columns - 1) * s(10)) / columns;
  const int row_h = s(64);
  state.row_height = row_h;
  state.row_rects.clear();
  state.row_rects.reserve(state.themes.size());
  const int rows = (static_cast<int>(state.themes.size()) + columns - 1) / columns;
  state.content_height = rows * (row_h + s(10)) + s(8);
  const int max_scroll =
      std::max(0, state.content_height -
                      static_cast<int>(state.content_rect.bottom -
                                       state.content_rect.top));
  state.scroll = std::max(0, std::min(state.scroll, max_scroll));

  const int saved = SaveDC(hdc);
  IntersectClipRect(hdc, state.content_rect.left, state.content_rect.top,
                    state.content_rect.right, state.content_rect.bottom);
  for (size_t index = 0; index < state.themes.size(); ++index) {
    const ThemeRecord& theme = state.themes[index];
    const int col = static_cast<int>(index) % columns;
    const int row = static_cast<int>(index) / columns;
    RECT card = {
        state.content_rect.left + col * (card_width + s(10)),
        state.content_rect.top + row * (row_h + s(10)) - state.scroll,
        state.content_rect.left + col * (card_width + s(10)) + card_width,
        state.content_rect.top + row * (row_h + s(10)) - state.scroll + row_h};
    state.row_rects.push_back(card);
    const bool chosen = state.selected.count(theme.identifier) != 0;
    ui::FillRoundRect(hdc, card, s(10),
                      chosen ? colors.selected_fill : colors.card,
                      chosen ? colors.accent : colors.hairline,
                      chosen ? 2 : 1);
    RECT check = {card.left + s(12), card.top + (row_h - s(18)) / 2,
                  card.left + s(30), card.top + (row_h + s(18)) / 2};
    ui::TriCheckbox(hdc, check, chosen ? 1 : 0, true, colors);
    RECT dots = {card.left + s(40), card.top, card.left + s(84), card.bottom};
    DrawThemeDots(hdc, dots, theme, colors, owner->dpi_);
    const bool applied =
        theme.identifier == owner->appearance_.snapshot().theme_id ||
        (!owner->appearance_.snapshot().configured_light_scheme_id.empty() &&
         theme.light_scheme_id ==
             owner->appearance_.snapshot().configured_light_scheme_id);
    const bool preview = theme.identifier == owner->draft_.theme_id;
    const bool independent_dark =
        owner->draft_.independent_dark &&
        theme.dark_scheme_id == owner->draft_.configured_dark_scheme_id;
    const std::wstring tag =
        PaletteTag(applied, preview, independent_dark);
    ui::Text(hdc, ui::Widen(theme.title),
             {card.left + s(90), card.top + s(8), card.right - s(12),
              card.top + s(32)},
             s(12), colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                      DT_END_ELLIPSIS);
    if (!tag.empty()) {
      ui::Text(hdc, tag,
               {card.left + s(90), card.top + s(30), card.right - s(12),
                card.bottom - s(5)},
               s(10), colors.accent, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                          DT_END_ELLIPSIS);
    }
  }
  RestoreDC(hdc, saved);

  const int footer_y = client.bottom - s(66);
  ui::Hairline(hdc, s(24), client.right - s(24), footer_y, colors.hairline);
  ui::Text(hdc, L"内置皮肤不参与选择", {s(24), footer_y + s(10), s(260),
                                        client.bottom - s(10)},
           s(11), colors.secondary);
  state.done_rect = {client.right - s(188), footer_y + s(14),
                     client.right - s(104), footer_y + s(50)};
  state.delete_rect = {client.right - s(94), footer_y + s(14),
                       client.right - s(24), footer_y + s(50)};
  ui::FillRoundRect(hdc, state.done_rect, s(8), colors.card, colors.hairline, 1);
  ui::Text(hdc, L"完成", state.done_rect, s(12), colors.text,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  const bool can_delete = !state.selected.empty();
  const COLORREF danger =
      can_delete ? colors.destructive : colors.disabled;
  ui::FillRoundRect(hdc, state.delete_rect, s(8), danger, danger, 1);
  ui::Text(hdc, L"删除所选", state.delete_rect, s(12), RGB(255, 255, 255),
           DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  if (state.focus_index >= 0 &&
      state.focus_index < BatchFocusCount(state)) {
    RECT focus = {};
    if (state.focus_index == 0) {
      focus = {s(16), s(48), s(144), s(86)};
    } else if (state.focus_index <= static_cast<int>(state.themes.size())) {
      const RECT row = state.row_rects[static_cast<size_t>(state.focus_index - 1)];
      if (row.bottom > state.content_rect.top &&
          row.top < state.content_rect.bottom) {
        focus = row;
      }
    } else if (state.focus_index == static_cast<int>(state.themes.size()) + 1) {
      focus = state.done_rect;
    } else {
      focus = state.delete_rect;
    }
    if (!IsRectEmpty(&focus)) {
      InflateRect(&focus, -s(2), -s(2));
      DrawFocusRect(hdc, &focus);
    }
  }
}

LRESULT CALLBACK ThemeBatchProc(HWND hwnd, UINT message, WPARAM wparam,
                                LPARAM lparam) {
  auto* state = reinterpret_cast<ThemeBatchState*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    state = reinterpret_cast<ThemeBatchState*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    state->hwnd = hwnd;
  }
  if (!state) {
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  switch (message) {
    case WM_PAINT: {
      PAINTSTRUCT paint = {};
      HDC hdc = BeginPaint(hwnd, &paint);
      RECT client = {};
      GetClientRect(hwnd, &client);
      HDC memory = CreateCompatibleDC(hdc);
      HBITMAP bitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
      HGDIOBJ old = SelectObject(memory, bitmap);
      BatchPaint(*state, memory);
      BitBlt(hdc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
      SelectObject(memory, old);
      DeleteObject(bitmap);
      DeleteDC(memory);
      EndPaint(hwnd, &paint);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_LBUTTONDOWN: {
      POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      SetFocus(hwnd);
      if (PtInRect(&state->close_rect, point)) {
        DestroyWindow(hwnd);
        return 0;
      }
      if (PtInRect(&state->select_rect, point)) {
        BatchActivate(state->owner, *state, 0);
        state->focus_index = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (PtInRect(&state->done_rect, point)) {
        BatchActivate(state->owner, *state,
                      static_cast<int>(state->themes.size()) + 1);
        return 0;
      }
      if (PtInRect(&state->delete_rect, point)) {
        BatchActivate(state->owner, *state,
                      static_cast<int>(state->themes.size()) + 2);
        return 0;
      }
      if (PtInRect(&state->content_rect, point)) {
        for (size_t i = 0; i < state->row_rects.size(); ++i) {
          if (PtInRect(&state->row_rects[i], point)) {
            state->focus_index = static_cast<int>(i) + 1;
            BatchActivate(state->owner, *state, state->focus_index);
            return 0;
          }
        }
      }
      return 0;
    }
    case WM_MOUSEWHEEL: {
      const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
      state->scroll -= (delta / WHEEL_DELTA) * state->owner->S(54);
      state->scroll = std::max(0, state->scroll);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_KEYDOWN: {
      const int count = BatchFocusCount(*state);
      switch (wparam) {
        case VK_ESCAPE:
          DestroyWindow(hwnd);
          return 0;
        case VK_TAB: {
          const int delta = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
          state->focus_index = (state->focus_index + delta + count) % count;
          BatchEnsureFocusVisible(*state);
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
        case VK_UP:
          if (state->focus_index > 1 &&
              state->focus_index <= static_cast<int>(state->themes.size())) {
            --state->focus_index;
            BatchEnsureFocusVisible(*state);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        case VK_DOWN:
          if (state->focus_index >= 1 &&
              state->focus_index < static_cast<int>(state->themes.size())) {
            ++state->focus_index;
            BatchEnsureFocusVisible(*state);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        case VK_SPACE:
        case VK_RETURN:
          if (state->focus_index == 0 ||
              state->focus_index <= static_cast<int>(state->themes.size())) {
            BatchActivate(state->owner, *state, state->focus_index);
          } else {
            BatchActivate(state->owner, *state, state->focus_index);
          }
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        default:
          break;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool RunThemeBatchManagerImpl(SettingsWindowImpl* owner,
                              std::set<std::string> initial_selection,
                              std::vector<ThemeDeleteTarget>& targets) {
  if (!owner) {
    return false;
  }
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW cls = {};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = ThemeBatchProc;
    cls.hInstance = owner->instance_;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = nullptr;
    cls.lpszClassName = L"RimeFlowThemeBatchManager";
    RegisterClassExW(&cls);
    registered = true;
  }
  ThemeBatchState state;
  state.owner = owner;
  state.themes = owner->draft_.catalog.UserThemes();
  for (const auto& theme : state.themes) {
    if (initial_selection.count(theme.identifier)) {
      state.selected.insert(theme.identifier);
    }
  }
  RECT rect = {0, 0, owner->S(740), owner->S(590)};
  AdjustWindowRectEx(&rect, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, 0);
  HWND hwnd = CreateWindowExW(
      0, L"RimeFlowThemeBatchManager", L"管理自定义皮肤",
      WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, rect.right - rect.left,
      rect.bottom - rect.top, owner->hwnd(), nullptr, owner->instance_, &state);
  if (!hwnd) {
    return false;
  }
  CenterModalOnOwner(hwnd, owner->hwnd());
  RunModalWindow(hwnd, owner->hwnd());
  if (!state.accepted_targets.empty()) {
    targets = std::move(state.accepted_targets);
    return true;
  }
  return false;
}

bool RunThemeBatchManager(SettingsWindowImpl* owner,
                          std::set<std::string> initial_selection,
                          std::vector<ThemeDeleteTarget>& targets) {
  return RunThemeBatchManagerImpl(owner, std::move(initial_selection), targets);
}

struct DeleteConfirmState {
  SettingsWindowImpl* owner = nullptr;
  HWND hwnd = nullptr;
  std::vector<ThemeDeleteTarget> targets;
  int focus_index = 0;  // 0 cancel (default), 1 confirm
  bool accepted = false;
  RECT cancel_rect = {};
  RECT confirm_rect = {};
  RECT close_rect = {};
  int content_height = 0;
  int scroll = 0;
  RECT content_rect = {};
};

void ConfirmPaint(DeleteConfirmState& state, HDC hdc) {
  SettingsWindowImpl* owner = state.owner;
  const ui::UiColors colors = owner->Colors();
  RECT client = {};
  GetClientRect(state.hwnd, &client);
  auto s = [owner](int value) { return owner->S(value); };
  ui::FillRectColor(hdc, client, colors.window);
  state.close_rect = {client.right - s(42), s(16), client.right - s(16), s(42)};
  ui::Text(hdc, L"删除 " + std::to_wstring(state.targets.size()) +
                    L" 个自定义皮肤？",
           {s(24), s(18), client.right - s(56), s(48)}, s(18), colors.text,
           DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  ui::Text(hdc, L"×", state.close_rect, s(18), colors.secondary,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE);

  const int footer_y = client.bottom - s(68);
  state.content_rect = {s(24), s(58), client.right - s(24),
                        footer_y - s(70)};
  const int list_top = state.content_rect.top;
  const int row_h = s(40);
  const int list_height =
      std::min(static_cast<int>(state.targets.size()) * row_h, s(196));
  state.content_height = static_cast<int>(state.targets.size()) * row_h;
  const int saved = SaveDC(hdc);
  IntersectClipRect(hdc, state.content_rect.left, list_top,
                    state.content_rect.right, list_top + list_height);
  for (size_t i = 0; i < state.targets.size(); ++i) {
    const ThemeRecord& theme = state.targets[i].theme;
    RECT row = {state.content_rect.left,
                list_top + static_cast<int>(i) * row_h - state.scroll,
                state.content_rect.right,
                list_top + static_cast<int>(i) * row_h - state.scroll + row_h};
    if (row.bottom < list_top || row.top > list_top + list_height) continue;
    ui::FillRectColor(hdc, row, colors.card);
    RECT dots = {row.left + s(10), row.top, row.left + s(50), row.bottom};
    DrawThemeDots(hdc, dots, theme, colors, owner->dpi_);
    const bool applied =
        theme.light_scheme_id ==
        owner->appearance_.snapshot().configured_light_scheme_id;
    const bool preview = theme.identifier == owner->draft_.theme_id;
    const bool independent =
        owner->draft_.independent_dark &&
        theme.dark_scheme_id == owner->draft_.configured_dark_scheme_id;
    const std::wstring tag = PaletteTag(applied, preview, independent);
    ui::Text(hdc, ui::Widen(theme.title),
             {row.left + s(58), row.top, row.right - s(120), row.bottom},
             s(12), colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                      DT_END_ELLIPSIS);
    if (!tag.empty()) {
      ui::Text(hdc, tag,
               {row.right - s(116), row.top, row.right - s(10), row.bottom},
               s(10), colors.accent,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    ui::Hairline(hdc, row.left, row.right, row.bottom - 1, colors.hairline);
  }
  RestoreDC(hdc, saved);
  ui::FillRoundRect(hdc, {state.content_rect.left, list_top,
                          state.content_rect.right, list_top + list_height},
                    s(10), colors.card, colors.hairline, 1);

  bool deletes_applied = false;
  bool deletes_dark = false;
  for (const auto& target : state.targets) {
    if (target.theme.light_scheme_id ==
        owner->appearance_.snapshot().configured_light_scheme_id) {
      deletes_applied = true;
    }
    if (owner->draft_.independent_dark &&
        target.theme.dark_scheme_id ==
            owner->draft_.configured_dark_scheme_id) {
      deletes_dark = true;
    }
  }
  std::wstring explanation;
  if (deletes_applied) {
    const ThemeRecord* fallback = owner->draft_.catalog.DefaultBuiltIn();
    explanation = L"正在使用的皮肤将切换为默认皮肤“" +
                  ui::Widen(fallback ? fallback->title : "内置默认") +
                  L"”。";
  } else if (deletes_dark) {
    explanation = L"独立深色引用被删除时将改为跟随当前皮肤。";
  } else {
    explanation = L"仅删除正在预览的皮肤时，将回到上次应用的皮肤。";
  }
  int text_y = list_top + list_height + s(14);
  ui::Text(hdc, explanation,
           {s(24), text_y, client.right - s(24), text_y + s(44)}, s(12),
           colors.text, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
  text_y += s(48);
  ui::Text(hdc, L"确认后立即生效，无法通过“取消”恢复。",
           {s(24), text_y, client.right - s(24), text_y + s(30)}, s(11),
           colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  ui::Hairline(hdc, s(24), client.right - s(24), footer_y, colors.hairline);
  state.cancel_rect = {client.right - s(180), footer_y + s(14),
                       client.right - s(100), footer_y + s(50)};
  state.confirm_rect = {client.right - s(92), footer_y + s(14),
                        client.right - s(24), footer_y + s(50)};
  ui::FillRoundRect(hdc, state.cancel_rect, s(8), colors.card, colors.hairline,
                    1);
  ui::Text(hdc, L"取消", state.cancel_rect, s(12), colors.text,
           DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  ui::FillRoundRect(hdc, state.confirm_rect, s(8), colors.destructive,
                    colors.destructive, 1);
  ui::Text(hdc, L"确认删除", state.confirm_rect, s(12), RGB(255, 255, 255),
           DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  RECT focus = state.focus_index == 0 ? state.cancel_rect : state.confirm_rect;
  InflateRect(&focus, -s(2), -s(2));
  DrawFocusRect(hdc, &focus);
}

LRESULT CALLBACK DeleteConfirmProc(HWND hwnd, UINT message, WPARAM wparam,
                                   LPARAM lparam) {
  auto* state = reinterpret_cast<DeleteConfirmState*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    state = reinterpret_cast<DeleteConfirmState*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    state->hwnd = hwnd;
  }
  if (!state) {
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  switch (message) {
    case WM_PAINT: {
      PAINTSTRUCT paint = {};
      HDC hdc = BeginPaint(hwnd, &paint);
      RECT client = {};
      GetClientRect(hwnd, &client);
      HDC memory = CreateCompatibleDC(hdc);
      HBITMAP bitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
      HGDIOBJ old = SelectObject(memory, bitmap);
      ConfirmPaint(*state, memory);
      BitBlt(hdc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
      SelectObject(memory, old);
      DeleteObject(bitmap);
      DeleteDC(memory);
      EndPaint(hwnd, &paint);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_LBUTTONDOWN: {
      POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      SetFocus(hwnd);
      if (PtInRect(&state->close_rect, point) ||
          PtInRect(&state->cancel_rect, point)) {
        DestroyWindow(hwnd);
        return 0;
      }
      if (PtInRect(&state->confirm_rect, point)) {
        state->accepted = true;
        DestroyWindow(hwnd);
        return 0;
      }
      return 0;
    }
    case WM_MOUSEWHEEL: {
      state->scroll -= (GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA) *
                       state->owner->S(48);
      state->scroll = std::max(0, state->scroll);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_KEYDOWN:
      switch (wparam) {
        case VK_ESCAPE:
          DestroyWindow(hwnd);
          return 0;
        case VK_TAB:
        case VK_LEFT:
        case VK_RIGHT:
          state->focus_index = 1 - state->focus_index;
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        case VK_RETURN:
          if (state->focus_index == 1) {
            state->accepted = true;
            DestroyWindow(hwnd);
          } else {
            DestroyWindow(hwnd);
          }
          return 0;
        default:
          break;
      }
      break;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

bool RunDeleteConfirmation(SettingsWindowImpl* owner,
                           const std::vector<ThemeDeleteTarget>& targets) {
  if (!owner || targets.empty()) {
    return false;
  }
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW cls = {};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = DeleteConfirmProc;
    cls.hInstance = owner->instance_;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszClassName = L"RimeFlowThemeDeleteConfirm";
    RegisterClassExW(&cls);
    registered = true;
  }
  DeleteConfirmState state;
  state.owner = owner;
  state.targets = targets;
  const int list_height =
      std::min(static_cast<int>(targets.size()) * owner->S(40),
               owner->S(196));
  const int height = owner->S(246) + list_height;
  RECT rect = {0, 0, owner->S(500), height};
  AdjustWindowRectEx(&rect, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, 0);
  HWND hwnd = CreateWindowExW(
      0, L"RimeFlowThemeDeleteConfirm", L"确认删除自定义皮肤",
      WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, rect.right - rect.left,
      rect.bottom - rect.top, owner->hwnd(), nullptr, owner->instance_, &state);
  if (!hwnd) {
    return false;
  }
  CenterModalOnOwner(hwnd, owner->hwnd());
  RunModalWindow(hwnd, owner->hwnd());
  return state.accepted;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
