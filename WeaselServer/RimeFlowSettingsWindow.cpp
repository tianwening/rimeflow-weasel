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
#include <commctrl.h>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <dwmapi.h>
#include <imm.h>
#include <mutex>
#include <shellapi.h>

#include <WeaselUtility.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "comctl32.lib")

namespace rimeflow {
namespace settings {

LRESULT CALLBACK SettingsWindowProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK SettingsContentProc(HWND, UINT, WPARAM, LPARAM);

namespace {

constexpr int kSidebarLogicalWidth = 200;
constexpr int kHeaderLogicalHeight = 86;
constexpr int kFooterLogicalHeight = 58;
constexpr int kNavBaseId = 1200;
const wchar_t kMainClass[] = L"RimeFlowSettingsCenterWindow";
const wchar_t kContentClass[] = L"RimeFlowSettingsContent";
const wchar_t kPortalClass[] = L"RimeFlowSettingsPortal";

SettingsWindowImpl* g_settings_window = nullptr;
std::mutex g_portal_mutex;
HWND g_portal_hwnd = nullptr;
bool g_has_pending_route = false;
SettingsRoute g_pending_route = SettingsRoute::Appearance;

bool IsColorDark(COLORREF color) {
  return (GetRValue(color) * 299 + GetGValue(color) * 587 +
          GetBValue(color) * 114) < 360;
}

COLORREF MixColor(COLORREF left, COLORREF right, int percent) {
  const int inverse = 100 - percent;
  return RGB((GetRValue(left) * inverse + GetRValue(right) * percent) / 100,
             (GetGValue(left) * inverse + GetGValue(right) * percent) / 100,
             (GetBValue(left) * inverse + GetBValue(right) * percent) / 100);
}

COLORREF ToColorRef(ThemeColor color) {
  return RGB(color.r, color.g, color.b);
}

std::string HexColor(ThemeColor color) {
  char buffer[16] = {};
  sprintf_s(buffer, sizeof(buffer), "#%02X%02X%02X", color.r, color.g,
            color.b);
  return buffer;
}

UINT WidgetIdForRoute(SettingsRoute route) {
  switch (route) {
    case SettingsRoute::Appearance:
    case SettingsRoute::Home:
      return 0;
    case SettingsRoute::Rules:
      return 1;
    case SettingsRoute::Dictionaries:
      return 2;
    case SettingsRoute::ClipboardHistory:
    case SettingsRoute::Devices:
      return 3;
  }
  return 0;
}

void DrawNavGlyph(HDC hdc, int index, RECT rect, COLORREF color) {
  const int stroke =
      std::max(1, static_cast<int>((rect.bottom - rect.top) / 12));
  HPEN pen = CreatePen(PS_SOLID, stroke, color);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  HGDIOBJ old_brush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  const int cx = (rect.left + rect.right) / 2;
  const int cy = (rect.top + rect.bottom) / 2;
  const int w = rect.right - rect.left;
  const int h = rect.bottom - rect.top;
  switch (index) {
    case 0: {
      const int r = std::min(w, h) / 3;
      Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);
      Ellipse(hdc, cx - r, cy - r / 2, cx - r / 2, cy);
      Ellipse(hdc, cx + r / 2, cy - r / 2, cx + r, cy);
      Ellipse(hdc, cx - r / 3, cy + r / 2, cx + r / 3, cy + r);
      break;
    }
    case 1: {
      RECT body = {rect.left + w / 6, rect.top + h / 5, rect.right - w / 6,
                   rect.bottom - h / 5};
      RoundRect(hdc, body.left, body.top, body.right, body.bottom, 4, 4);
      MoveToEx(hdc, body.left + 3, cy - 3, nullptr);
      LineTo(hdc, body.right - 3, cy - 3);
      MoveToEx(hdc, body.left + 3, cy + 3, nullptr);
      LineTo(hdc, body.right - 6, cy + 3);
      break;
    }
    case 2: {
      const int bar_w = std::max(2, w / 6);
      for (int i = -1; i <= 1; ++i) {
        const int bx = cx + i * (bar_w + 2);
        Rectangle(hdc, bx - bar_w / 2, rect.top + h / 5 + (i + 1) * 2,
                  bx + bar_w / 2, rect.bottom - h / 5);
      }
      break;
    }
    case 3: {
      RECT body = {rect.left + w / 4, rect.top + h / 4, rect.right - w / 4,
                   rect.bottom - h / 6};
      Rectangle(hdc, body.left, body.top, body.right, body.bottom);
      Rectangle(hdc, cx - w / 8, rect.top + h / 7, cx + w / 8,
                rect.top + h / 3);
      MoveToEx(hdc, body.left + 4, cy + 1, nullptr);
      LineTo(hdc, body.right - 4, cy + 1);
      break;
    }
    default:
      break;
  }
  SelectObject(hdc, old_brush);
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
}

void DrawCheckbox(HDC hdc, RECT rect, int state, bool enabled,
                  const ui::UiColors& colors) {
  ui::TriCheckbox(hdc, rect, state, enabled, colors);
}

std::vector<std::string> SplitWidgetValues(const std::string& text) {
  std::vector<std::string> result;
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = text.find('\n', start);
    result.push_back(text.substr(
        start, end == std::string::npos ? std::string::npos : end - start));
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return result;
}

std::string SelectedOptionValue(const Widget& widget, int selected) {
  if (selected < 0 || selected >= static_cast<int>(widget.options.size())) {
    return {};
  }
  if (!widget.auxiliary.empty()) {
    const auto values = SplitWidgetValues(widget.auxiliary);
    if (selected < static_cast<int>(values.size())) {
      return values[selected];
    }
  }
  return ui::Narrow(widget.options[selected]);
}

bool IsSearchEditCommand(const std::string& command) {
  return command == "rules.search" || command == "dict.search" ||
         command == "clip.search" || command == "dev.search";
}

LRESULT CALLBACK WidgetSubclassProc(HWND hwnd,
                                    UINT message,
                                    WPARAM wparam,
                                    LPARAM lparam,
                                    UINT_PTR subclass_id,
                                    DWORD_PTR ref_data) {
  auto* self = reinterpret_cast<SettingsWindowImpl*>(ref_data);
  if (self && message == WM_KEYDOWN) {
    if (wparam == VK_TAB) {
      const bool reverse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      PostMessageW(self->hwnd_, kMsgSettingsMoveFocus,
                   reinterpret_cast<WPARAM>(hwnd), reverse ? 1 : 0);
      return 0;
    }
    if (wparam == VK_RETURN) {
      for (const auto& widget : self->widgets_) {
        if (widget.hwnd != hwnd) {
          continue;
        }
        if (widget.kind == WidgetKind::Button && !widget.disabled) {
          PostMessageW(hwnd, BM_CLICK, 0, 0);
          return 0;
        }
        if (widget.kind == WidgetKind::Edit &&
            IsSearchEditCommand(widget.command)) {
          PostMessageW(self->hwnd_, kMsgSettingsRelayout, 0, 0);
          return 0;
        }
      }
    }
  }
  if (message == WM_NCDESTROY) {
    RemoveWindowSubclass(hwnd, WidgetSubclassProc, subclass_id);
  }
  return DefSubclassProc(hwnd, message, wparam, lparam);
}

bool SamePeerList(const std::vector<sync::PeerInfo>& left,
                  const std::vector<sync::PeerInfo>& right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (size_t i = 0; i < left.size(); ++i) {
    if (left[i].device_id != right[i].device_id ||
        left[i].display_name != right[i].display_name ||
        left[i].platform != right[i].platform ||
        left[i].status != right[i].status) {
      return false;
    }
  }
  return true;
}

}  // namespace

SettingsWindowImpl::SettingsWindowImpl(HINSTANCE instance,
                                       sync::SyncService* service)
    : instance_(instance), sync_service_(service) {
  nav_labels_ = {
      L"外观与皮肤",
      L"输入规则",
      L"词库管理",
      L"剪贴板",
      L"设备同步未连接",
  };
  if (instance_) {
    brand_icon_ =
        static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(102),
                                     IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
  }
}

SettingsWindowImpl::~SettingsWindowImpl() {
  Destroy();
}

int SettingsWindowImpl::S(int logical_pixels) const {
  return ui::Scale(logical_pixels, dpi_);
}

ui::UiColors SettingsWindowImpl::Colors() const {
  return ui::Colors(dark_);
}

bool SettingsWindowImpl::IsDark() {
  const int mode = GetRimeFlowAppearanceMode();
  if (mode == 2) {
    return true;
  }
  if (mode == 1) {
    return false;
  }
  return ui::IsSystemDarkPreference();
}

bool SettingsWindowImpl::English() const {
  return PRIMARYLANGID(GetThreadUILanguage()) == LANG_ENGLISH;
}

std::wstring SettingsWindowImpl::Tr(const wchar_t* english,
                                    const wchar_t* chinese) const {
  return English() ? english : chinese;
}

void SettingsWindowImpl::UpdateDpi() {
  UINT dpi = 96;
  HDC dc = GetDC(hwnd_ ? hwnd_ : nullptr);
  if (dc) {
    dpi = static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSX));
    ReleaseDC(hwnd_ ? hwnd_ : nullptr, dc);
  }
  if (dpi < 96 || dpi > 480) {
    dpi = 96;
  }
  if (dpi == dpi_ && body_font_) {
    return;
  }
  dpi_ = dpi;
  if (body_font_) DeleteObject(body_font_);
  if (small_font_) DeleteObject(small_font_);
  if (title_font_) DeleteObject(title_font_);
  body_font_ = ui::MakeFont(S(13), FW_NORMAL);
  small_font_ = ui::MakeFont(S(11), FW_NORMAL);
  title_font_ = ui::MakeFont(S(22), FW_SEMIBOLD);
}

void SettingsWindowImpl::ApplyWindowTheme() {
  dark_ = IsDark();
  if (cached_field_brush_) {
    DeleteObject(cached_field_brush_);
  }
  cached_field_brush_ = CreateSolidBrush(Colors().field_bg);
  const BOOL dark_title = dark_ ? TRUE : FALSE;
  // Attribute 20 is the documented dark-mode frame attribute. Failure is
  // harmless on older Windows versions.
  DwmSetWindowAttribute(hwnd_, 20, &dark_title, sizeof(dark_title));
  DwmSetWindowAttribute(hwnd_, 19, &dark_title, sizeof(dark_title));
}

bool SettingsWindowImpl::Create() {
  if (hwnd_) {
    return true;
  }
  WNDCLASSEXW main_class = {};
  main_class.cbSize = sizeof(main_class);
  main_class.style = CS_HREDRAW | CS_VREDRAW;
  main_class.lpfnWndProc = SettingsWindowProc;
  main_class.hInstance = instance_;
  main_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  main_class.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(102));
  main_class.hbrBackground = nullptr;
  main_class.lpszClassName = kMainClass;
  RegisterClassExW(&main_class);

  WNDCLASSEXW content_class = {};
  content_class.cbSize = sizeof(content_class);
  content_class.style = CS_HREDRAW | CS_VREDRAW;
  content_class.lpfnWndProc = SettingsContentProc;
  content_class.hInstance = instance_;
  content_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  content_class.hbrBackground = nullptr;
  content_class.lpszClassName = kContentClass;
  RegisterClassExW(&content_class);

  UpdateDpi();
  const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
  RECT window_rect = {0, 0, S(900), S(640)};
  AdjustWindowRectEx(&window_rect, style, FALSE, 0);
  hwnd_ = CreateWindowExW(0, kMainClass, L"行云笺设置",
                          style | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
                          window_rect.right - window_rect.left,
                          window_rect.bottom - window_rect.top, nullptr, nullptr,
                          instance_, this);
  if (!hwnd_) {
    return false;
  }
  ApplyWindowTheme();
  content_hwnd_ = CreateWindowExW(
      0, kContentClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
      0, 0, 100, 100, hwnd_, nullptr, instance_, this);
  if (!content_hwnd_) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    return false;
  }
  CreateSidebarControls();
  SetTimer(hwnd_, kSettingsStatusTimer, 1500, nullptr);
  return true;
}

void SettingsWindowImpl::Destroy() {
  if (destroying_) {
    return;
  }
  destroying_ = true;
  WaitForBackgroundOperations();
  if (shared_webview_) {
    shared_webview_->Close();
    shared_webview_.reset();
  }
  if (hwnd_) {
    KillTimer(hwnd_, kSettingsStatusTimer);
    KillTimer(hwnd_, kSettingsSearchTimer);
  }
  ClearWidgets();
  if (content_hwnd_) {
    DestroyWindow(content_hwnd_);
    content_hwnd_ = nullptr;
  }
  for (HWND& nav : nav_hwnds_) {
    if (nav) {
      DestroyWindow(nav);
      nav = nullptr;
    }
  }
  if (hwnd_) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
  if (cached_field_brush_) {
    DeleteObject(cached_field_brush_);
    cached_field_brush_ = nullptr;
  }
  if (body_font_) DeleteObject(body_font_);
  if (small_font_) DeleteObject(small_font_);
  if (title_font_) DeleteObject(title_font_);
  body_font_ = small_font_ = title_font_ = nullptr;
  destroying_ = false;
}

void SettingsWindowImpl::Hide() {
  if (hwnd_) {
    ShowWindow(hwnd_, SW_HIDE);
  }
}

bool SettingsWindowImpl::Show(SettingsRoute route) {
  if (!hwnd_ && !Create()) {
    return false;
  }
  if (!IsWindowVisible(hwnd_)) {
    shared_pending_style_.clear();
  }
  ApplyWindowTheme();
  SelectRoute(route);
  ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOWNORMAL);
  SetForegroundWindow(hwnd_);
  if (IsSharedAppearanceActive()) {
    UpdateSharedWebViewBounds();
    if (shared_webview_) {
      shared_webview_->NotifyRefresh();
      shared_webview_->Focus();
    }
  }
  return true;
}

void SettingsWindowImpl::CreateSidebarControls() {
  for (int index = 0; index < static_cast<int>(nav_hwnds_.size()); ++index) {
    nav_hwnds_[index] = CreateWindowExW(
        0, L"BUTTON", nav_labels_[index].c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kNavBaseId + index)),
        instance_, nullptr);
    if (nav_hwnds_[index]) {
      SendMessageW(nav_hwnds_[index], WM_SETFONT,
                   reinterpret_cast<WPARAM>(body_font_), TRUE);
    }
  }
}

void SettingsWindowImpl::LayoutSidebar() {
  RECT client = {};
  GetClientRect(hwnd_, &client);
  client_w_ = static_cast<int>(client.right - client.left);
  client_h_ = static_cast<int>(client.bottom - client.top);
  const int sidebar_w = S(kSidebarLogicalWidth);
  int y = S(176);
  for (int index = 0; index < 4; ++index) {
    MoveWindow(nav_hwnds_[index], S(14), y, sidebar_w - S(28), S(40), TRUE);
    y += S(46);
  }
  const int status_top = std::max(S(120), client_h_ - S(68));
  MoveWindow(nav_hwnds_[4], S(14), status_top, sidebar_w - S(28), S(44), TRUE);
  if (content_hwnd_) {
    MoveWindow(content_hwnd_, sidebar_w, 0,
               std::max(1, client_w_ - sidebar_w), client_h_, TRUE);
  }
}

void SettingsWindowImpl::DrawSidebar(HDC hdc) {
  RECT client = {};
  GetClientRect(hwnd_, &client);
  const int sidebar_w = S(kSidebarLogicalWidth);
  const ui::UiColors colors = Colors();
  ui::FillRectColor(hdc, {0, 0, sidebar_w, client.bottom}, colors.sidebar);
  ui::FillRectColor(hdc, {sidebar_w - 1, 0, sidebar_w, client.bottom},
                    colors.hairline);
  if (brand_icon_) {
    DrawIconEx(hdc, S(24), S(46), brand_icon_, S(32), S(32), 0, nullptr,
               DI_NORMAL);
  } else {
    RECT logo = {S(24), S(46), S(56), S(78)};
    ui::FillRoundRect(hdc, logo, S(8), colors.card, colors.hairline, 1);
    ui::Text(hdc, L"行", logo, S(20), colors.text,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  }
  ui::Text(hdc, Tr(L"RimeFlow", L"行云笺"), {S(66), S(45), sidebar_w - S(12), S(70)},
           S(18), colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE,
           FW_SEMIBOLD);
  ui::Text(hdc, L"RimeFlow", {S(66), S(68), sidebar_w - S(12), S(86)}, S(10),
           colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

void SettingsWindowImpl::DrawNavWidget(const Widget& widget,
                                       DRAWITEMSTRUCT* draw) {
  if (!draw) {
    return;
  }
  HDC hdc = draw->hDC;
  RECT rect = draw->rcItem;
  const ui::UiColors colors = Colors();
  const int index = widget.id - kNavBaseId;
  const bool focused = (draw->itemState & ODS_FOCUS) != 0;
  const bool pressed = (draw->itemState & ODS_SELECTED) != 0;
  if (index >= 0 && index < 4) {
    const bool selected =
        WidgetIdForRoute(route_) == static_cast<UINT>(index);
    if (selected) {
      ui::FillRoundRect(hdc, rect, S(8), colors.selected_fill,
                        colors.selected_fill, 1);
    } else if (pressed) {
      ui::FillRoundRect(hdc, rect, S(8), colors.hover, colors.hover, 1);
    } else {
      ui::FillRectColor(hdc, rect, colors.sidebar);
    }
    const COLORREF tint = selected ? colors.accent : colors.secondary;
    RECT icon = {rect.left + S(14), rect.top + S(11), rect.left + S(32),
                 rect.top + S(29)};
    DrawNavGlyph(hdc, index, icon, tint);
    RECT text = {rect.left + S(42), rect.top, rect.right - S(8), rect.bottom};
    const std::wstring label =
        index == 0   ? Tr(L"Appearance", L"外观与皮肤")
        : index == 1 ? Tr(L"Input rules", L"输入规则")
        : index == 2 ? Tr(L"Dictionaries", L"词库管理")
                     : Tr(L"Clipboard", L"剪贴板");
    ui::Text(hdc, label, text, S(13), selected ? colors.accent : colors.text,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE,
             selected ? FW_SEMIBOLD : FW_NORMAL);
  } else {
    ui::FillRoundRect(hdc, rect, S(9), colors.card, colors.hairline, 1);
    const bool healthy =
        last_sync_status_.core_loaded && !last_sync_status_.fatal_auth_error &&
        !last_sync_status_.device_id.empty() &&
        last_sync_status_.phase == "ready";
    const bool warning = !last_sync_status_.core_loaded ||
                         last_sync_status_.fatal_auth_error;
    const COLORREF dot = warning ? colors.destructive
                                 : (healthy ? colors.success
                                            : colors.secondary);
    RECT dot_rect = {rect.left + S(12), rect.top + S(17),
                     rect.left + S(20), rect.top + S(25)};
    ui::FillRoundRect(hdc, dot_rect, S(4), dot, dot, 1);
    RECT text = {rect.left + S(28), rect.top, rect.right - S(24),
                 rect.bottom};
    ui::Text(hdc, nav_labels_[4], text, S(11),
             warning ? colors.destructive : colors.secondary,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui::Chevron(hdc, {rect.right - S(22), rect.top + S(14),
                      rect.right - S(8), rect.top + S(30)},
                colors.secondary, false, true);
  }
  if (focused) {
    RECT focus = rect;
    InflateRect(&focus, -S(3), -S(3));
    SetTextColor(hdc, colors.accent);
    SetBkMode(hdc, TRANSPARENT);
    DrawFocusRect(hdc, &focus);
  }
}

void SettingsWindowImpl::RefreshSyncStatus() {
  if (!sync_service_) {
    nav_labels_[4] = Tr(L"Sync unavailable", L"同步服务不可用");
  } else {
    last_sync_status_ = sync_service_->GetStatus();
    if (!last_sync_status_.core_loaded) {
      nav_labels_[4] = Tr(L"Sync core missing", L"同步核心未安装");
    } else if (last_sync_status_.fatal_auth_error) {
      nav_labels_[4] = Tr(L"Device unauthorized", L"设备未授权");
    } else if (last_sync_status_.device_id.empty()) {
      nav_labels_[4] = Tr(L"Not paired", L"尚未配对设备");
    } else if (last_sync_status_.direct_peer_count > 0) {
      nav_labels_[4] = Tr(L"LAN direct", L"局域网直连");
    } else if (last_sync_status_.phase == "ready") {
      nav_labels_[4] =
          last_sync_status_.peer_count > 0
              ? (Tr(L"Sync connected", L"设备同步正常"))
              : Tr(L"Sync connected", L"同步已连接");
    } else if (last_sync_status_.server_url.empty()) {
      nav_labels_[4] =
          last_sync_status_.sync_clipboard
              ? Tr(L"Waiting for same Wi-Fi devices", L"等待同一 Wi-Fi 设备")
              : Tr(L"Paired · LAN", L"已配对 · 局域网");
    } else {
      nav_labels_[4] = Tr(L"Reconnecting", L"正在重新连接");
    }
  }
  if (nav_hwnds_[4]) {
    SetWindowTextW(nav_hwnds_[4], nav_labels_[4].c_str());
    InvalidateRect(nav_hwnds_[4], nullptr, TRUE);
  }
}

void SettingsWindowImpl::SelectRoute(SettingsRoute route) {
  if (route == SettingsRoute::Home) {
    route = SettingsRoute::Appearance;
  }
  const bool changed = route_ != route;
  route_ = route;
  scroll_y_ = 0;
  if (route == SettingsRoute::Appearance) {
    EnsureAppearance(true);
    if (appearance_available_) {
      EnsureSharedSettingsWebView();
    }
  } else {
    advanced_view_ = false;
  }
  if (!changed && !widgets_.empty()) {
    if (content_hwnd_) {
      UpdateSharedAppearanceSurface();
      if (IsSharedAppearanceActive()) {
        UpdateSharedWebViewBounds();
      } else {
        InvalidateRect(content_hwnd_, nullptr, TRUE);
      }
    }
    UpdateNavSelection();
    return;
  }
  if (route == SettingsRoute::Appearance && SharedSettingsReady()) {
    advanced_view_ = false;
  }
  if (route == SettingsRoute::Rules) {
    EnsureRules(true);
  } else if (route == SettingsRoute::Dictionaries) {
    EnsureDictionaries(true);
  } else if (route == SettingsRoute::ClipboardHistory ||
             route == SettingsRoute::Devices) {
    EnsureClipboard(true);
  }
  RefreshSyncStatus();
  for (int i = 0; i < 4; ++i) {
    if (nav_hwnds_[i]) {
      InvalidateRect(nav_hwnds_[i], nullptr, TRUE);
    }
  }
  if (content_hwnd_) {
    UpdateSharedAppearanceSurface();
    if (IsSharedAppearanceActive()) {
      UpdateSharedWebViewBounds();
    } else {
      Relayout();
    }
  }
  UpdateNavSelection();
}

void SettingsWindowImpl::UpdateNavSelection() {
  for (int i = 0; i < 4; ++i) {
    if (nav_hwnds_[i]) {
      InvalidateRect(nav_hwnds_[i], nullptr, TRUE);
    }
  }
}

void SettingsWindowImpl::ClearWidgets() {
  for (auto& widget : widgets_) {
    if (widget.hwnd) {
      DestroyWindow(widget.hwnd);
      widget.hwnd = nullptr;
    }
  }
  widgets_.clear();
}

void SettingsWindowImpl::RestoreFocus(const std::wstring& focus_id) {
  if (focus_id.empty()) {
    return;
  }
  for (auto& widget : widgets_) {
    if (ui::Widen(widget.command) == focus_id && widget.hwnd &&
        IsWindowVisible(widget.hwnd) && IsWindowEnabled(widget.hwnd)) {
      SetFocus(widget.hwnd);
      if (widget.kind == WidgetKind::Edit) {
        const int length = GetWindowTextLengthW(widget.hwnd);
        SendMessageW(widget.hwnd, EM_SETSEL, length, length);
      }
      return;
    }
  }
}

RECT MapRect(const SettingsWindowImpl* self, RECT rect, bool fixed);

void SettingsWindowImpl::Relayout() {
  if (!content_hwnd_ || !hwnd_ || destroying_) {
    return;
  }
  if (SharedSettingsReady()) {
    if (IsSharedAppearanceActive()) {
      UpdateSharedWebViewBounds();
      return;
    }
    UpdateSharedAppearanceSurface();
  }
  UpdateDpi();
  HWND focused = GetFocus();
  if (pending_focus_id_.empty() && focused) {
    for (const auto& widget : widgets_) {
      if (widget.hwnd == focused) {
        pending_focus_id_ = ui::Widen(widget.command);
        break;
      }
    }
  }
  const std::wstring focus_to_restore = pending_focus_id_;
  pending_focus_id_.clear();
  ClearWidgets();
  body_ops_.clear();
  fixed_ops_.clear();
  has_preview_ = false;

  RECT client = {};
  GetClientRect(content_hwnd_, &client);
  const int width = static_cast<int>(client.right);
  const int height = static_cast<int>(client.bottom);
  header_rect_ = {0, 0, width, S(kHeaderLogicalHeight)};
  footer_rect_ = {0, std::max(S(kHeaderLogicalHeight), height - S(kFooterLogicalHeight)),
                  width, height};
  body_rect_ = {0, header_rect_.bottom, width, footer_rect_.top};

  // Clamp scrolling after the first pass; if clamping changes position,
  // rebuild once more so child controls and paint operations stay aligned.
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (attempt > 0) {
      ClearWidgets();
      body_ops_.clear();
      fixed_ops_.clear();
      has_preview_ = false;
    }
    BuildCurrentPage();
    const int viewport =
        std::max(1, static_cast<int>(body_rect_.bottom - body_rect_.top));
    const int max_scroll = std::max(0, content_height_ - viewport);
    if (scroll_y_ > max_scroll) {
      scroll_y_ = max_scroll;
      continue;
    }
    SCROLLINFO info = {};
    info.cbSize = sizeof(info);
    info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMin = 0;
    info.nMax = std::max(0, content_height_ - 1);
    info.nPage = static_cast<UINT>(viewport);
    info.nPos = scroll_y_;
    SetScrollInfo(content_hwnd_, SB_VERT, &info, TRUE);
    break;
  }
  PositionWidgets();
  InvalidateRect(content_hwnd_, nullptr, TRUE);
  RestoreFocus(focus_to_restore);
  // Keep Apply/Cancel/page status reasonably fresh without stealing focus.
  if (content_hwnd_) {
    UpdateWindow(content_hwnd_);
  }
}

void SettingsWindowImpl::PositionWidgets() {
  RECT client = {};
  if (content_hwnd_) {
    GetClientRect(content_hwnd_, &client);
  }
  for (auto& widget : widgets_) {
    if (!widget.hwnd) {
      continue;
    }
    const bool inside = widget.rect.bottom > body_rect_.top &&
                        widget.rect.top < body_rect_.bottom &&
                        widget.rect.right > body_rect_.left &&
                        widget.rect.left < body_rect_.right;
    ShowWindow(widget.hwnd, inside ? SW_SHOWNA : SW_HIDE);
    EnableWindow(widget.hwnd, !widget.disabled);
    if (widget.kind == WidgetKind::Button) {
      InvalidateRect(widget.hwnd, nullptr, TRUE);
    }
  }
}

void SettingsWindowImpl::ScrollTo(int position) {
  if (!content_hwnd_) {
    return;
  }
  RECT client = {};
  GetClientRect(content_hwnd_, &client);
  const int viewport =
      std::max(1, static_cast<int>(body_rect_.bottom - body_rect_.top));
  const int max_scroll = std::max(0, content_height_ - viewport);
  const int clamped = std::max(0, std::min(position, max_scroll));
  if (clamped == scroll_y_) {
    return;
  }
  scroll_y_ = clamped;
  Relayout();
}

void SettingsWindowImpl::EnsureWidgetVisible(const Widget& widget) {
  if (widget.rect.top < body_rect_.top) {
    ScrollTo(scroll_y_ - (body_rect_.top - widget.rect.top) - S(16));
  } else if (widget.rect.bottom > body_rect_.bottom) {
    ScrollTo(scroll_y_ + (widget.rect.bottom - body_rect_.bottom) + S(16));
  }
}

void SettingsWindowImpl::MoveWidgetFocus(HWND from, bool reverse) {
  std::vector<size_t> candidates;
  for (size_t index = 0; index < widgets_.size(); ++index) {
    const Widget& widget = widgets_[index];
    if (!widget.hwnd || !IsWindow(widget.hwnd)) {
      continue;
    }
    if (!IsWindowVisible(widget.hwnd) || !IsWindowEnabled(widget.hwnd)) {
      continue;
    }
    if (widget.kind == WidgetKind::Edit &&
        (GetWindowLongW(widget.hwnd, GWL_STYLE) & ES_READONLY) != 0) {
      continue;
    }
    candidates.push_back(index);
  }
  if (candidates.empty()) {
    return;
  }
  size_t current = candidates.size();
  for (size_t i = 0; i < candidates.size(); ++i) {
    if (widgets_[candidates[i]].hwnd == from) {
      current = i;
      break;
    }
  }
  size_t next = 0;
  if (current == candidates.size()) {
    next = reverse ? candidates.size() - 1 : 0;
  } else {
    next = (current + (reverse ? candidates.size() - 1 : 1)) %
           candidates.size();
  }
  const Widget& target = widgets_[candidates[next]];
  const HWND target_hwnd = target.hwnd;
  const bool is_edit = target.kind == WidgetKind::Edit;
  const RECT rect = target.rect;
  SetFocus(target_hwnd);
  if (is_edit && IsWindow(target_hwnd)) {
    const int length = GetWindowTextLengthW(target_hwnd);
    SendMessageW(target_hwnd, EM_SETSEL, length, length);
  }
  if (rect.top < body_rect_.top) {
    ScrollTo(scroll_y_ - (body_rect_.top - rect.top) - S(16));
  } else if (rect.bottom > body_rect_.bottom) {
    ScrollTo(scroll_y_ + (rect.bottom - body_rect_.bottom) + S(16));
  }
}

void SettingsWindowImpl::Fill(RECT rect, COLORREF color, bool body) {
  PaintOp op;
  op.kind = PaintOp::Kind::Fill;
  op.fill = color;
  op.rect = MapRect(this, rect, !body);
  (body ? body_ops_ : fixed_ops_).push_back(std::move(op));
}

void SettingsWindowImpl::Round(RECT rect,
                               int radius,
                               COLORREF fill,
                               COLORREF border,
                               int border_width,
                               bool dashed,
                               bool body) {
  PaintOp op;
  op.kind = PaintOp::Kind::Round;
  op.rect = MapRect(this, rect, !body);
  op.radius = S(radius);
  op.fill = fill;
  op.border = border;
  op.border_width = std::max(1, S(border_width));
  op.dashed = dashed;
  (body ? body_ops_ : fixed_ops_).push_back(std::move(op));
}

void SettingsWindowImpl::Line(int x1, int x2, int y, COLORREF color, bool body) {
  PaintOp op;
  op.kind = PaintOp::Kind::Line;
  RECT rect = {x1, y, x2, y + 1};
  // Bypass vertical scroll mapping for the line: both x/y represent logical
  // content coordinates and follow the same transform as body widgets.
  RECT mapped = MapRect(this, rect, !body);
  op.rect = mapped;
  op.fill = color;
  (body ? body_ops_ : fixed_ops_).push_back(std::move(op));
}

void SettingsWindowImpl::Label(const std::wstring& text,
                               RECT rect,
                               int size,
                               COLORREF color,
                               UINT format,
                               int weight,
                               bool body) {
  PaintOp op;
  op.kind = PaintOp::Kind::Text;
  op.rect = MapRect(this, rect, !body);
  op.value = text;
  op.font_size = S(size);
  op.weight = weight;
  op.text = color;
  op.text_format = format;
  (body ? body_ops_ : fixed_ops_).push_back(std::move(op));
}

void SettingsWindowImpl::Circle(RECT rect, COLORREF fill, bool body) {
  PaintOp op;
  op.kind = PaintOp::Kind::Circle;
  op.rect = MapRect(this, rect, !body);
  op.fill = fill;
  (body ? body_ops_ : fixed_ops_).push_back(std::move(op));
}

RECT MapRect(const SettingsWindowImpl* self, RECT rect, bool fixed) {
  RECT mapped = {};
  const int dx = fixed ? 0 : static_cast<int>(self->body_rect_.left);
  const int dy = fixed ? 0 : static_cast<int>(self->body_rect_.top) - self->scroll_y_;
  mapped.left = dx + ui::Scale(rect.left, self->dpi_);
  mapped.top = dy + ui::Scale(rect.top, self->dpi_);
  mapped.right = dx + ui::Scale(rect.right, self->dpi_);
  mapped.bottom = dy + ui::Scale(rect.bottom, self->dpi_);
  return mapped;
}

Widget& SettingsWindowImpl::AddButton(const std::string& command,
                                      const std::wstring& accessible_name,
                                      RECT logical_rect,
                                      WidgetStyle style,
                                      const std::wstring& label,
                                      const std::wstring& sublabel,
                                      bool checked,
                                      bool disabled,
                                      const std::string& auxiliary,
                                      bool fixed) {
  Widget widget;
  widget.id = next_widget_id_++;
  widget.kind = WidgetKind::Button;
  widget.style = style;
  widget.command = command;
  widget.auxiliary = auxiliary;
  widget.label = label.empty() ? accessible_name : label;
  widget.sublabel = sublabel;
  widget.rect = MapRect(this, logical_rect, fixed);
  widget.checked = checked;
  widget.disabled = disabled;
  widget.hwnd = CreateWindowExW(
      0, L"BUTTON", accessible_name.c_str(),
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, widget.rect.left,
      widget.rect.top, widget.rect.right - widget.rect.left,
      widget.rect.bottom - widget.rect.top, content_hwnd_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(widget.id)), instance_,
      nullptr);
  if (widget.hwnd) {
    SendMessageW(widget.hwnd, WM_SETFONT,
                 reinterpret_cast<WPARAM>(body_font_), TRUE);
    SetWindowSubclass(widget.hwnd, WidgetSubclassProc, 1,
                      reinterpret_cast<DWORD_PTR>(this));
    if (disabled) {
      EnableWindow(widget.hwnd, FALSE);
    }
  }
  widgets_.push_back(std::move(widget));
  return widgets_.back();
}

Widget& SettingsWindowImpl::AddSegment(const std::string& command_prefix,
                                       int index,
                                       const std::wstring& label,
                                       RECT logical_rect,
                                       bool selected,
                                       bool first,
                                       bool last,
                                       bool disabled,
                                       bool fixed) {
  std::string command = command_prefix + ":" + std::to_string(index);
  std::wstring accessible = label;
  accessible += selected ? Tr(L", selected", L"，已选择")
                         : Tr(L", not selected", L"，未选择");
  Widget& widget =
      AddButton(command, accessible, logical_rect,
                first ? WidgetStyle::SegmentFirst
                      : (last ? WidgetStyle::SegmentLast : WidgetStyle::Segment),
                label, {}, selected, disabled, {}, fixed);
  return widget;
}

Widget& SettingsWindowImpl::AddToggle(const std::string& command,
                                      const std::wstring& label,
                                      const std::wstring& sublabel,
                                      RECT logical_rect,
                                      bool checked,
                                      bool disabled,
                                      bool fixed) {
  std::wstring accessible = label;
  accessible += checked ? Tr(L", on", L"，已开启")
                        : Tr(L", off", L"，已关闭");
  return AddButton(command, accessible, logical_rect, WidgetStyle::SwitchRow,
                   label, sublabel, checked, disabled, {}, fixed);
}

Widget& SettingsWindowImpl::AddTriRow(const std::string& command,
                                      const std::wstring& label,
                                      const std::wstring& sublabel,
                                      RECT logical_rect,
                                      int check_state,
                                      bool disabled,
                                      const std::string& auxiliary) {
  std::wstring accessible = label;
  accessible += check_state == 2
                    ? Tr(L", partially selected", L"，部分选中")
                    : (check_state == 1 ? Tr(L", selected", L"，已选中")
                                        : Tr(L", not selected", L"，未选中"));
  AddButton(command, accessible, logical_rect, WidgetStyle::TriRow, label,
            sublabel, check_state == 1, disabled, auxiliary);
  widgets_.back().check_state = check_state;
  return widgets_.back();
}

Widget& SettingsWindowImpl::AddEdit(const std::string& command,
                                    const std::wstring& accessible_name,
                                    const std::wstring& value,
                                    RECT logical_rect,
                                    const std::string& auxiliary,
                                    bool disabled,
                                    bool read_only,
                                    bool fixed) {
  Widget widget;
  widget.id = next_widget_id_++;
  widget.kind = WidgetKind::Edit;
  widget.command = command;
  widget.auxiliary = auxiliary;
  widget.label = accessible_name;
  widget.rect = MapRect(this, logical_rect, fixed);
  widget.disabled = disabled;
  const DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL |
                      (read_only ? ES_READONLY : 0) | WS_BORDER;
  widget.hwnd = CreateWindowExW(0, L"EDIT", value.c_str(), style,
                                widget.rect.left, widget.rect.top,
                                widget.rect.right - widget.rect.left,
                                widget.rect.bottom - widget.rect.top,
                                content_hwnd_,
                                reinterpret_cast<HMENU>(
                                    static_cast<INT_PTR>(widget.id)),
                                instance_, nullptr);
  if (widget.hwnd) {
    SendMessageW(widget.hwnd, WM_SETFONT,
                 reinterpret_cast<WPARAM>(body_font_), TRUE);
    SetWindowSubclass(widget.hwnd, WidgetSubclassProc, 1,
                      reinterpret_cast<DWORD_PTR>(this));
    if (disabled) EnableWindow(widget.hwnd, FALSE);
  }
  widgets_.push_back(std::move(widget));
  return widgets_.back();
}

Widget& SettingsWindowImpl::AddCombo(const std::string& command,
                                     const std::wstring& accessible_name,
                                     const std::vector<std::wstring>& options,
                                     int selected,
                                     RECT logical_rect,
                                     const std::string& auxiliary,
                                     bool disabled,
                                     bool fixed) {
  Widget widget;
  widget.id = next_widget_id_++;
  widget.kind = WidgetKind::Combo;
  widget.command = command;
  widget.auxiliary = auxiliary;
  widget.label = accessible_name;
  widget.options = options;
  widget.rect = MapRect(this, logical_rect, fixed);
  widget.disabled = disabled;
  widget.hwnd = CreateWindowExW(
      0, L"COMBOBOX", L"",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
      widget.rect.left, widget.rect.top, widget.rect.right - widget.rect.left,
      S(220), content_hwnd_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(widget.id)), instance_,
      nullptr);
  if (widget.hwnd) {
    SendMessageW(widget.hwnd, WM_SETFONT,
                 reinterpret_cast<WPARAM>(body_font_), TRUE);
    SetWindowSubclass(widget.hwnd, WidgetSubclassProc, 1,
                      reinterpret_cast<DWORD_PTR>(this));
    for (const auto& option : options) {
      SendMessageW(widget.hwnd, CB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(option.c_str()));
    }
    if (selected >= 0 && selected < static_cast<int>(options.size())) {
      SendMessageW(widget.hwnd, CB_SETCURSEL, selected, 0);
    }
    if (disabled) EnableWindow(widget.hwnd, FALSE);
  }
  widgets_.push_back(std::move(widget));
  return widgets_.back();
}

void SettingsWindowImpl::DrawPaintOp(HDC hdc, const PaintOp& op) {
  switch (op.kind) {
    case PaintOp::Kind::Fill:
      ui::FillRectColor(hdc, op.rect, op.fill);
      break;
    case PaintOp::Kind::Round:
      ui::FillRoundRect(hdc, op.rect, op.radius, op.fill, op.border,
                        op.border_width, op.dashed);
      break;
    case PaintOp::Kind::Line:
      ui::FillRectColor(hdc, op.rect, op.fill);
      break;
    case PaintOp::Kind::Text:
      ui::Text(hdc, op.value, op.rect, op.font_size, op.text, op.text_format,
               op.weight);
      break;
    case PaintOp::Kind::Circle:
      ui::FillRoundRect(hdc, op.rect, std::min(op.rect.right - op.rect.left,
                                               op.rect.bottom - op.rect.top) /
                                          2,
                        op.fill, op.fill, 1);
      break;
  }
}

void SettingsWindowImpl::RenderContent(HDC hdc) {
  RECT client = {};
  GetClientRect(content_hwnd_, &client);
  const int width = static_cast<int>(client.right);
  const int height = static_cast<int>(client.bottom);
  HDC memory = CreateCompatibleDC(hdc);
  HBITMAP bitmap = CreateCompatibleBitmap(hdc, width, height);
  HGDIOBJ old_bitmap = SelectObject(memory, bitmap);
  const ui::UiColors colors = Colors();
  ui::FillRectColor(memory, client, colors.window);

  const int saved = SaveDC(memory);
  IntersectClipRect(memory, body_rect_.left, body_rect_.top, body_rect_.right,
                    body_rect_.bottom);
  for (const auto& op : body_ops_) {
    DrawPaintOp(memory, op);
  }
  if (has_preview_) {
    DrawPreview(memory, preview_rect_, preview_large_);
  }
  RestoreDC(memory, saved);

  for (const auto& op : fixed_ops_) {
    DrawPaintOp(memory, op);
  }
  BitBlt(hdc, 0, 0, width, height, memory, 0, 0, SRCCOPY);
  SelectObject(memory, old_bitmap);
  DeleteObject(bitmap);
  DeleteDC(memory);
}

void SettingsWindowImpl::DrawWidget(const Widget& widget,
                                    DRAWITEMSTRUCT* draw) {
  if (!draw) {
    return;
  }
  HDC hdc = draw->hDC;
  RECT rect = draw->rcItem;
  const ui::UiColors colors = Colors();
  const bool focused = (draw->itemState & ODS_FOCUS) != 0;
  const bool pressed = (draw->itemState & ODS_SELECTED) != 0;
  const bool disabled = widget.disabled;
  const COLORREF text_color = disabled ? colors.disabled : colors.text;
  const WidgetStyle style = widget.style;

  switch (style) {
    case WidgetStyle::Primary: {
      const COLORREF fill = disabled ? colors.disabled
                                     : (pressed ? MixColor(colors.accent, RGB(0, 0, 0), 12)
                                                : colors.accent);
      ui::FillRoundRect(hdc, rect, S(8), fill, fill, 1);
      ui::Text(hdc, widget.label, rect, S(13), RGB(255, 255, 255),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
      break;
    }
    case WidgetStyle::Danger: {
      const COLORREF fill =
          disabled ? colors.disabled
                   : (pressed ? MixColor(colors.destructive, RGB(0, 0, 0), 12)
                              : colors.destructive);
      ui::FillRoundRect(hdc, rect, S(8), fill, fill, 1);
      ui::Text(hdc, widget.label, rect, S(13), RGB(255, 255, 255),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
      break;
    }
    case WidgetStyle::Link: {
      ui::FillRectColor(
          hdc, rect,
          widget.surface == CLR_INVALID ? colors.card : widget.surface);
      ui::Text(hdc, widget.label, rect, S(13), disabled ? colors.disabled
                                                       : colors.accent,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      break;
    }
    case WidgetStyle::Ghost: {
      ui::FillRoundRect(hdc, rect, S(8), pressed ? colors.hover : colors.card,
                        colors.hairline, 1);
      ui::Text(hdc, widget.label, rect, S(13), text_color,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      break;
    }
    case WidgetStyle::SegmentFirst:
    case WidgetStyle::Segment:
    case WidgetStyle::SegmentLast: {
      const COLORREF fill =
          widget.checked ? colors.card
                         : (pressed ? colors.hover : colors.control_bg);
      ui::FillRoundRect(hdc, rect, S(7), fill,
                        widget.checked ? colors.hairline : colors.control_bg, 1);
      ui::Text(hdc, widget.label, rect, S(12),
               disabled ? colors.disabled
                        : (widget.checked ? colors.accent : colors.secondary),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE,
               widget.checked ? FW_SEMIBOLD : FW_NORMAL);
      break;
    }
    case WidgetStyle::Tab: {
      ui::FillRectColor(hdc, rect, colors.window);
      ui::Text(hdc, widget.label, rect, S(13),
               disabled ? colors.disabled
                        : (widget.checked ? colors.accent : colors.secondary),
               DT_CENTER | DT_VCENTER | DT_SINGLELINE,
               widget.checked ? FW_SEMIBOLD : FW_NORMAL);
      if (widget.checked) {
        RECT underline = {rect.left + S(10), rect.bottom - S(3),
                          rect.right - S(10), rect.bottom};
        ui::FillRectColor(hdc, underline, colors.accent);
      }
      break;
    }
    case WidgetStyle::SwitchRow: {
      ui::FillRectColor(hdc, rect, colors.card);
      RECT title = {rect.left + S(16), rect.top + S(8),
                    rect.right - S(64), rect.top + S(29)};
      ui::Text(hdc, widget.label, title, S(13), text_color,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      if (!widget.sublabel.empty()) {
        RECT sub = {rect.left + S(16), rect.top + S(25),
                    rect.right - S(64), rect.bottom - S(4)};
        ui::Text(hdc, widget.sublabel, sub, S(11),
                 disabled ? colors.disabled : colors.secondary,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      }
      RECT sw = {rect.right - S(52), rect.top + (rect.bottom - rect.top) / 2 - S(11),
                 rect.right - S(16), rect.top + (rect.bottom - rect.top) / 2 + S(11)};
      ui::Switch(hdc, sw, !disabled, widget.checked, colors);
      ui::Hairline(hdc, rect.left + S(16), rect.right - S(16), rect.bottom - 1,
                   colors.hairline);
      break;
    }
    case WidgetStyle::TriRow: {
      ui::FillRectColor(
          hdc, rect,
          widget.surface == CLR_INVALID ? colors.card : widget.surface);
      const int pad_x = S(14);
      RECT check = {rect.left + pad_x, rect.top + S(7),
                    rect.left + pad_x + S(18), rect.top + S(25)};
      DrawCheckbox(hdc, check, widget.check_state, !disabled, colors);
      const int content_left = rect.left + pad_x + S(28);
      int content_right = rect.right - pad_x;
      if (!widget.auxiliary.empty()) {
        const std::wstring auxiliary = ui::Widen(widget.auxiliary);
        const int badge_width =
            std::max(S(46), std::min(S(116),
                                     ui::TextWidth(hdc, auxiliary, S(10),
                                                   FW_SEMIBOLD) +
                                         S(18)));
        RECT badge = {rect.right - pad_x - badge_width, rect.top + S(7),
                      rect.right - pad_x, rect.top + S(27)};
        const bool active = widget.check_state != 0 && !disabled;
        const COLORREF badge_fill =
            active ? colors.selected_fill : colors.preview_bg;
        const COLORREF badge_border =
            active ? colors.accent : colors.hairline;
        const COLORREF badge_text =
            disabled ? colors.disabled : (active ? colors.accent : colors.secondary);
        ui::FillRoundRect(hdc, badge, S(10), badge_fill, badge_border, 1);
        ui::Text(hdc, auxiliary, badge, S(10), badge_text,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
        content_right = badge.left - S(8);
      }
      RECT title = {content_left, rect.top + S(5),
                    std::max(content_left + S(36), content_right),
                    rect.top + S(25)};
      ui::Text(hdc, widget.label, title, S(13), text_color,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
               widget.label_weight);
      if (!widget.sublabel.empty()) {
        RECT sub = {content_left, rect.top + S(27), rect.right - pad_x,
                    rect.bottom - S(5)};
        if (sub.bottom > sub.top) {
          ui::Text(hdc, widget.sublabel, sub, S(11),
                   disabled ? colors.disabled : colors.secondary,
                   DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS,
                   FW_NORMAL);
        }
      }
      break;
    }
    case WidgetStyle::ThemeCard:
    case WidgetStyle::AddCard: {
      if (style == WidgetStyle::AddCard) {
        ui::FillRoundRect(hdc, rect, S(10), colors.card, colors.hairline, 1,
                          true);
        RECT plus = {rect.left, rect.top + S(18), rect.right,
                     rect.top + S(48)};
        ui::Text(hdc, L"+", plus, S(25), colors.secondary,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT label = {rect.left, rect.bottom - S(34), rect.right,
                      rect.bottom - S(12)};
        ui::Text(hdc, Tr(L"Custom", L"自定义"), label, S(11),
                 colors.secondary,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        break;
      }
      const bool selected = widget.checked;
      ui::FillRoundRect(hdc, rect, S(10),
                        selected ? colors.selected_fill : colors.card,
                        selected ? colors.accent : colors.hairline,
                        selected ? 2 : 1);
      const ThemeRecord* theme = nullptr;
      if (!widget.auxiliary.empty()) {
        theme = draft_.catalog.Find(widget.auxiliary);
      }
      ThemeColor light = {179, 64, 48, 255};
      ThemeColor dark = {43, 51, 73, 255};
      if (theme) {
        light = ResolveThemePalette(theme->light).back;
        dark = ResolveThemePalette(theme->dark).back;
      }
      const int cx = (rect.left + rect.right) / 2;
      const int cy = rect.top + S(34);
      const int r = S(12);
      RECT left_circle = {cx - r - S(5), cy - r, cx + r - S(5), cy + r};
      RECT right_circle = {cx - r + S(5), cy - r, cx + r + S(5), cy + r};
      ui::FillRoundRect(hdc, left_circle, r, ToColorRef(light), colors.hairline,
                        1);
      ui::FillRoundRect(hdc, right_circle, r, ToColorRef(dark),
                        selected ? colors.card : colors.hairline, 2);
      RECT title = {rect.left + S(6), rect.bottom - S(34),
                    rect.right - S(6), rect.bottom - S(12)};
      ui::Text(hdc, widget.label, title, S(11),
               selected ? colors.accent : text_color,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
               selected ? FW_SEMIBOLD : FW_NORMAL);
      if (widget.checked) {
        RECT badge = {rect.right - S(27), rect.top + S(5),
                      rect.right - S(8), rect.top + S(24)};
        ui::FillRoundRect(hdc, badge, S(9), colors.accent, colors.accent, 1);
        ui::CheckIcon(hdc, badge, RGB(255, 255, 255), std::max(1, S(2)));
      } else if (widget.marked) {
        RECT dot = {rect.right - S(16), rect.top + S(9),
                    rect.right - S(8), rect.top + S(17)};
        ui::FillRoundRect(hdc, dot, S(4), colors.success, colors.success, 1);
      }
      break;
    }
    case WidgetStyle::Swatch: {
      COLORREF fill = colors.accent;
      if (!widget.auxiliary.empty() && widget.auxiliary.front() == '#') {
        unsigned long value = std::strtoul(widget.auxiliary.c_str() + 1,
                                           nullptr, 16);
        fill = RGB((value >> 16) & 0xff, (value >> 8) & 0xff, value & 0xff);
      }
      ui::FillRoundRect(hdc, rect, S(6), fill, colors.hairline, 1);
      break;
    }
    default: {
      ui::FillRoundRect(hdc, rect, S(8),
                        pressed ? colors.hover : colors.card, colors.hairline,
                        1);
      ui::Text(hdc, widget.label, rect, S(13), text_color,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE |
                   (widget.label.size() > 18 ? DT_END_ELLIPSIS : 0));
      break;
    }
  }

  if (focused) {
    RECT focus = rect;
    InflateRect(&focus, -S(3), -S(3));
    SetBkMode(hdc, TRANSPARENT);
    DrawFocusRect(hdc, &focus);
  }
}

void SettingsWindowImpl::DispatchButton(const Widget& widget) {
  const std::string& command = widget.command;
  if (command == "nav:appearance") {
    SelectRoute(SettingsRoute::Appearance);
  } else if (command == "nav:rules") {
    SelectRoute(SettingsRoute::Rules);
  } else if (command == "nav:dictionaries") {
    SelectRoute(SettingsRoute::Dictionaries);
  } else if (command == "nav:clipboard") {
    SelectRoute(SettingsRoute::ClipboardHistory);
  } else if (command == "nav:devices") {
    SelectRoute(SettingsRoute::Devices);
  } else if (command == "appearance:advanced") {
    advanced_view_ = true;
    advanced_tab_ = 0;
    scroll_y_ = 0;
    Relayout();
  } else if (command == "appearance:common") {
    advanced_view_ = false;
    scroll_y_ = 0;
    if (SharedSettingsReady()) {
      std::string error;
      ReloadSharedAppearance(error);
      UpdateSharedAppearanceSurface();
      UpdateSharedWebViewBounds();
      if (shared_webview_) {
        shared_webview_->NotifyRefresh();
        shared_webview_->Focus();
      }
      return;
    }
    Relayout();
  } else if (command == "appearance:tab:0") {
    advanced_tab_ = 0;
    Relayout();
  } else if (command == "appearance:tab:1") {
    advanced_tab_ = 1;
    Relayout();
  } else if (command == "appearance:tab:2") {
    advanced_tab_ = 2;
    Relayout();
  } else if (command == "appearance:tab:3") {
    advanced_tab_ = 3;
    Relayout();
  } else if (command.rfind("appearance:mode:", 0) == 0) {
    const int mode = static_cast<int>(command.back() - '0');
    if (mode >= 0 && mode <= 2) {
      draft_.mode = static_cast<AppearanceMode>(mode);
      draft_dirty_ = true;
      if (mode != 0) {
        dark_ = mode == 2;
        ApplyWindowTheme();
      }
      Relayout();
    }
  } else if (command.rfind("appearance:layout:", 0) == 0) {
    const bool vertical = command.back() == 'v';
    draft_.style_values["style/layout/type"] =
        vertical ? "vertical" : "horizontal";
    draft_dirty_ = true;
    Relayout();
  } else if (command.rfind("theme:select:", 0) == 0) {
    SelectTheme(command.substr(std::strlen("theme:select:")));
  } else if (command == "theme:create") {
    CreateThemeFromCurrent();
  } else if (command == "theme:copy") {
    CreateThemeFromCurrent();
  } else if (command == "theme:rename") {
    RenameCurrentTheme();
  } else if (command == "theme:delete") {
    DeleteCurrentTheme();
  } else if (command == "theme:folder") {
    OpenThemeFolder();
  } else if (command == "theme:batch") {
    OpenBatchDeleteManager();
  } else if (command == "theme:colors") {
    show_color_editor_ = !show_color_editor_;
    Relayout();
  } else if (command == "theme:colors:light") {
    color_editor_dark_ = false;
    Relayout();
  } else if (command == "theme:colors:dark") {
    color_editor_dark_ = true;
    Relayout();
  } else if (command.rfind("theme:color:", 0) == 0) {
    // command = theme:color:<light|dark>:<color key>
    const size_t second = command.find(':', std::strlen("theme:color:"));
    if (second != std::string::npos) {
      const bool dark = command.substr(std::strlen("theme:color:"),
                                       second - std::strlen("theme:color:")) ==
                        "dark";
      selected_color_key_ = command.substr(second + 1);
      color_editor_dark_ = dark;
      // The actual picker is handled from the edit control when it exists;
      // opening the picker from the swatch button is deferred here.
      const ThemeRecord* theme = CurrentTheme();
      if (theme && theme->is_user()) {
        const ThemeScheme& scheme = dark ? theme->dark : theme->light;
        auto it = scheme.values.find(selected_color_key_);
        if (it != scheme.values.end()) {
          ApplyThemeColorChange(selected_color_key_, it->second, dark, true);
        }
      }
    }
  } else if (command.rfind("appearance:dark-theme:", 0) == 0) {
    draft_.independent_dark = command != "appearance:dark-theme:follow";
    if (draft_.independent_dark) {
      draft_.configured_dark_scheme_id =
          command.substr(std::strlen("appearance:dark-theme:"));
    }
    draft_dirty_ = true;
    Relayout();
  } else if (command == "appearance:restore") {
    RestoreAppearanceDefaults();
  } else if (command == "appearance:apply") {
    ApplyAppearance();
  } else if (command == "appearance:cancel") {
    CancelAppearance();
  } else if (command == "appearance:retry") {
    appearance_initialized_ = false;
    appearance_available_ = false;
    EnsureAppearance(true);
    Relayout();
  } else if (command == "appearance:toggle-independent-dark") {
    draft_.independent_dark = !draft_.independent_dark;
    if (!draft_.independent_dark) {
      const ThemeRecord* current = CurrentTheme();
      if (current) {
        draft_.configured_dark_scheme_id = current->dark_scheme_id;
      }
    } else if (draft_.configured_dark_scheme_id.empty()) {
      const ThemeRecord* current = CurrentTheme();
      if (current) {
        draft_.configured_dark_scheme_id = current->dark_scheme_id;
      }
    }
    draft_dirty_ = true;
    Relayout();
  } else if (command.rfind("togglestyle:", 0) == 0) {
    const std::string key = command.substr(std::strlen("togglestyle:"));
    const auto it_value = draft_.style_values.find(key);
    const bool current =
        it_value != draft_.style_values.end() && it_value->second == "true";
    draft_.style_values[key] = current ? "false" : "true";
    draft_dirty_ = true;
    Relayout();
  } else if (command == "appearance:large-preview") {
    preview_large_ = !preview_large_;
    Relayout();
  } else if (command.rfind("rules:", 0) == 0) {
    if (command == "rules:toggle") {
      rules_.enabled = !rules_.enabled;
      SaveRules();
    } else if (command == "rules:add") {
      LoadRunningApplications();
      OpenRunningAppPicker();
    } else if (command == "rules:default:0" ||
               command == "rules:default:1" ||
               command == "rules:default:2") {
      rules_.default_mode =
          static_cast<AppDefaultMode>(command.back() - '0');
      SaveRules();
    } else if (command.rfind("rules:mode:", 0) == 0) {
      const std::string prefix = "rules:mode:";
      if (command.size() > prefix.size() + 2 &&
          command[command.size() - 2] == ':') {
        const int mode = command.back() - '0';
        const std::string app_id =
            command.substr(prefix.size(),
                           command.size() - prefix.size() - 2);
        if (mode >= 0 && mode <= 2) {
          SetRuleMode(app_id, mode);
        }
      }
    } else if (command.rfind("rules:clear:", 0) == 0) {
      ClearRuleOverride(command.substr(std::strlen("rules:clear:")));
    } else if (command.rfind("rules:remove:", 0) == 0) {
      RemoveRule(command.substr(std::strlen("rules:remove:")));
    }
  } else if (command.rfind("dict:", 0) == 0) {
    if (command == "dict:retry") {
      EnsureDictionaries(true);
      Relayout();
    } else if (command == "dict:folder") {
      OpenDictionaryFolder();
    } else if (command.rfind("dict:expand:", 0) == 0) {
      const std::string id = command.substr(std::strlen("dict:expand:"));
      if (dict_expanded_groups_.count(id)) {
        dict_expanded_groups_.erase(id);
      } else {
        dict_expanded_groups_.insert(id);
      }
      Relayout();
    } else if (command.rfind("dict:expand-section:", 0) == 0) {
      const std::string key =
          command.substr(std::strlen("dict:expand-section:"));
      if (dict_expanded_sections_.count(key)) {
        dict_expanded_sections_.erase(key);
      } else {
        dict_expanded_sections_.insert(key);
      }
      Relayout();
    } else if (command.rfind("dict:group:", 0) == 0) {
      const std::string id = command.substr(std::strlen("dict:group:"));
      const auto group_it =
          std::find_if(dict_catalog_.groups.begin(), dict_catalog_.groups.end(),
                       [&](const dictionary::CatalogGroup& group) {
                         return group.id == id;
                       });
      if (group_it != dict_catalog_.groups.end()) {
        std::set<std::string> scope = group_it->ItemIds();
        int enabled = 0;
        for (const auto& item : scope) {
          if (dict_enabled_.count(item)) ++enabled;
        }
        if (!dict_busy_ && !dict_unmanaged_override_) {
          ToggleDictionaryScope(scope,
                                enabled < static_cast<int>(scope.size()));
        } else {
          Relayout();
        }
      }
    } else if (command.rfind("dict:section:", 0) == 0) {
      const std::string key = command.substr(std::strlen("dict:section:"));
      const size_t slash = key.find('/');
      if (slash == std::string::npos) {
        return;
      }
      const std::string group_id = key.substr(0, slash);
      const std::string section_id = key.substr(slash + 1);
      for (const auto& group : dict_catalog_.groups) {
        if (group.id != group_id) continue;
        for (const auto& section : group.sections) {
          if (section.id != section_id) continue;
          std::set<std::string> scope(section.item_ids.begin(),
                                      section.item_ids.end());
          int enabled = 0;
          for (const auto& item : scope) {
            if (dict_enabled_.count(item)) ++enabled;
          }
          if (!dict_busy_ && !dict_unmanaged_override_) {
            ToggleDictionaryScope(scope,
                                  enabled < static_cast<int>(scope.size()));
          } else {
            Relayout();
          }
          return;
        }
      }
    } else if (command.rfind("dict:item:", 0) == 0) {
      if (!dict_busy_ && !dict_unmanaged_override_) {
        const std::string id = command.substr(std::strlen("dict:item:"));
        std::set<std::string> scope = {id};
        ToggleDictionaryScope(scope, !dict_enabled_.count(id));
      }
    }
  } else if (command.rfind("clip:tab:", 0) == 0) {
    SelectRoute(command == "clip:tab:devices" ? SettingsRoute::Devices
                                              : SettingsRoute::ClipboardHistory);
  } else if (command == "clip:sync") {
    ToggleClipboardSync();
  } else if (command == "clip:autowrite") {
    ToggleClipboardAutoWrite();
  } else if (command == "clip:reconnect") {
    ReconnectClipboard();
  } else if (command.rfind("clip:copy:", 0) == 0) {
    CopyHistoryEntry(static_cast<size_t>(
        std::strtoull(command.substr(std::strlen("clip:copy:")).c_str(),
                      nullptr, 10)));
  } else if (command == "dev:add") {
    ShowInviteDialog();
  } else if (command == "dev:join") {
    ShowJoinDialog();
  } else if (command == "dev:refresh") {
    RefreshDevicesAsync();
  } else if (command == "dev:reset") {
    ConfirmResetPairing();
  } else if (command.rfind("dev:revoke:", 0) == 0) {
    const std::string device_id = command.substr(std::strlen("dev:revoke:"));
    std::wstring name = ui::Widen(device_id);
    for (const auto& peer : peers_) {
      if (peer.device_id == device_id) {
        name = ui::Widen(peer.display_name);
        break;
      }
    }
    RevokeDevice(device_id, name);
  }
}

void SettingsWindowImpl::OnCommand(WORD id, WORD notification, HWND control) {
  auto it = std::find_if(widgets_.begin(), widgets_.end(),
                         [&](const Widget& widget) {
                           return widget.id == static_cast<int>(id);
                         });
  if (it == widgets_.end()) {
    return;
  }
  if (it->kind == WidgetKind::Button) {
    if (notification == BN_CLICKED) {
      DispatchButton(*it);
    } else if (notification == BN_SETFOCUS) {
      InvalidateRect(it->hwnd, nullptr, TRUE);
      EnsureWidgetVisible(*it);
    } else if (notification == BN_KILLFOCUS) {
      InvalidateRect(it->hwnd, nullptr, TRUE);
    }
    return;
  }
  if (it->kind == WidgetKind::Edit) {
    if (notification == EN_CHANGE) {
      wchar_t buffer[2048] = {};
      GetWindowTextW(control, buffer, _countof(buffer));
      const std::string value = ui::Narrow(buffer);
      const std::string& command = it->command;
      if (command == "rules.search") {
        const bool changed = rules_search_ != buffer;
        rules_search_ = buffer;
        if (changed) {
          SetTimer(hwnd_, kSettingsSearchTimer, 180, nullptr);
        }
      } else if (command == "dict.search") {
        const bool changed = dict_search_ != buffer;
        dict_search_ = buffer;
        if (changed) {
          SetTimer(hwnd_, kSettingsSearchTimer, 180, nullptr);
        }
      } else if (command == "clip.search") {
        const bool changed = clip_search_ != buffer;
        clip_search_ = buffer;
        if (changed) {
          SetTimer(hwnd_, kSettingsSearchTimer, 180, nullptr);
        }
      } else if (command == "dev.search") {
        const bool changed = device_search_ != buffer;
        device_search_ = buffer;
        if (changed) {
          SetTimer(hwnd_, kSettingsSearchTimer, 180, nullptr);
        }
      } else if (command == "page_size") {
        const int parsed = _wtoi(buffer);
        if (parsed >= 3 && parsed <= 9) {
          draft_.page_size = parsed;
          draft_dirty_ = true;
          InvalidateRect(content_hwnd_, nullptr, TRUE);
        }
      } else if (command.rfind("style:", 0) == 0) {
        draft_.style_values[command.substr(std::strlen("style:"))] = value;
        draft_dirty_ = true;
        InvalidateRect(content_hwnd_, nullptr, TRUE);
      } else if (command.rfind("themecolor:", 0) == 0) {
        // themecolor:<light|dark>:<key>
        const size_t first = command.find(':', std::strlen("themecolor:"));
        if (first != std::string::npos) {
          const bool dark =
              command.substr(std::strlen("themecolor:"),
                             first - std::strlen("themecolor:")) == "dark";
          const std::string key = command.substr(first + 1);
          ThemeRecord* theme = nullptr;
          for (auto& item : draft_.catalog.themes) {
            if (item.identifier == draft_.theme_id) {
              theme = &item;
              break;
            }
          }
          if (theme && theme->is_user()) {
            (dark ? theme->dark : theme->light).values[key] = value;
            draft_dirty_ = true;
            InvalidateRect(content_hwnd_, nullptr, TRUE);
          }
        }
      }
    } else if (notification == EN_KILLFOCUS) {
      pending_focus_id_.clear();
      if (IsSearchEditCommand(it->command)) {
        KillTimer(hwnd_, kSettingsSearchTimer);
        PostMessageW(hwnd_, kMsgSettingsRelayout, 0, 0);
      }
    }
    return;
  }
  if (it->kind == WidgetKind::Combo && notification == CBN_SELCHANGE) {
    const int selected = static_cast<int>(
        SendMessageW(control, CB_GETCURSEL, 0, 0));
    if (selected < 0 ||
        selected >= static_cast<int>(it->options.size())) {
      return;
    }
    const std::string value = SelectedOptionValue(*it, selected);
    const std::string& command = it->command;
    if (command.rfind("stylecombo:", 0) == 0) {
      draft_.style_values[command.substr(std::strlen("stylecombo:"))] =
          value;
      draft_dirty_ = true;
      Relayout();
    } else if (command.rfind("fontcombo:", 0) == 0) {
      draft_.style_values[command.substr(std::strlen("fontcombo:"))] =
          value;
      draft_dirty_ = true;
      Relayout();
    } else if (command == "rules.default") {
      rules_.default_mode = static_cast<AppDefaultMode>(selected);
      SaveRules();
    } else if (command == "darkthemecombo") {
      const auto values = SplitWidgetValues(it->auxiliary);
      if (selected >= 0 && selected < static_cast<int>(values.size())) {
        draft_.configured_dark_scheme_id = values[selected];
        draft_.independent_dark = true;
        draft_dirty_ = true;
        Relayout();
      }
    } else if (command == "theme:color-format") {
      const std::string format =
          selected == 0 ? "abgr" : (selected == 1 ? "argb" : "rgba");
      ThemeRecord* theme = nullptr;
      for (auto& item : draft_.catalog.themes) {
        if (item.identifier == draft_.theme_id) {
          theme = &item;
          break;
        }
      }
      if (theme && theme->is_user()) {
        (color_editor_dark_ ? theme->dark : theme->light).values
            ["color_format"] = format;
        draft_dirty_ = true;
        Relayout();
      }
    }
  }
}

LRESULT CALLBACK SettingsWindowProc(HWND hwnd, UINT message, WPARAM wparam,
                                    LPARAM lparam) {
  auto* self = reinterpret_cast<SettingsWindowImpl*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    self = reinterpret_cast<SettingsWindowImpl*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (self) {
    return self->OnWindowMessage(message, wparam, lparam);
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT CALLBACK SettingsContentProc(HWND hwnd, UINT message, WPARAM wparam,
                                     LPARAM lparam) {
  auto* self = reinterpret_cast<SettingsWindowImpl*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    self = reinterpret_cast<SettingsWindowImpl*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  if (self) {
    return self->OnContentMessage(message, wparam, lparam);
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT SettingsWindowImpl::OnWindowMessage(UINT message, WPARAM wparam,
                                            LPARAM lparam) {
  switch (message) {
    case WM_SIZE:
      if (wparam != SIZE_MINIMIZED) {
        LayoutSidebar();
        Relayout();
      }
      return 0;
    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      RECT minimum = {0, 0, S(860), S(600)};
      const DWORD style =
          static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
      const DWORD ex_style =
          static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
      AdjustWindowRectEx(&minimum, style, FALSE, ex_style);
      info->ptMinTrackSize.x = minimum.right - minimum.left;
      info->ptMinTrackSize.y = minimum.bottom - minimum.top;
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_PAINT: {
      PAINTSTRUCT paint = {};
      HDC hdc = BeginPaint(hwnd_, &paint);
      RECT client = {};
      GetClientRect(hwnd_, &client);
      HDC memory = CreateCompatibleDC(hdc);
      HBITMAP bitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
      HGDIOBJ old = SelectObject(memory, bitmap);
      DrawSidebar(memory);
      BitBlt(hdc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
      SelectObject(memory, old);
      DeleteObject(bitmap);
      DeleteDC(memory);
      EndPaint(hwnd_, &paint);
      return 0;
    }
    case WM_DRAWITEM: {
      auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
      if (draw && draw->CtlID >= kNavBaseId &&
          draw->CtlID < kNavBaseId + nav_hwnds_.size()) {
        Widget widget;
        widget.id = static_cast<int>(draw->CtlID);
        DrawNavWidget(widget, draw);
        return TRUE;
      }
      return TRUE;
    }
    case WM_COMMAND: {
      const WORD id = LOWORD(wparam);
      if (id >= kNavBaseId && id < kNavBaseId + nav_hwnds_.size()) {
        const int index = id - kNavBaseId;
        if (index == 0) SelectRoute(SettingsRoute::Appearance);
        if (index == 1) SelectRoute(SettingsRoute::Rules);
        if (index == 2) SelectRoute(SettingsRoute::Dictionaries);
        if (index == 3) SelectRoute(SettingsRoute::ClipboardHistory);
        if (index == 4) SelectRoute(SettingsRoute::Devices);
        return 0;
      }
      break;
    }
    case WM_TIMER:
      if (wparam == kSettingsSearchTimer) {
        KillTimer(hwnd_, kSettingsSearchTimer);
        HWND focused = GetFocus();
        bool composing = false;
        if (focused) {
          HIMC context = ImmGetContext(focused);
          if (context) {
            composing =
                ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0) > 0;
            ImmReleaseContext(focused, context);
          }
        }
        if (composing) {
          SetTimer(hwnd_, kSettingsSearchTimer, 120, nullptr);
        } else {
          Relayout();
        }
        return 0;
      }
      if (wparam == kSettingsStatusTimer) {
        const sync::SyncStatusSnapshot before = last_sync_status_;
        const std::vector<sync::PeerInfo> before_peers = peers_;
        RefreshSyncStatus();
        if (route_ == SettingsRoute::ClipboardHistory ||
            route_ == SettingsRoute::Devices) {
          if (clipboard_initialized_ && content_hwnd_ && sync_service_) {
            bool changed =
                before.sync_clipboard != last_sync_status_.sync_clipboard ||
                before.auto_write != last_sync_status_.auto_write ||
                before.phase != last_sync_status_.phase ||
                before.core_loaded != last_sync_status_.core_loaded ||
                before.device_id != last_sync_status_.device_id ||
                before.peer_count != last_sync_status_.peer_count ||
                before.fatal_auth_error != last_sync_status_.fatal_auth_error ||
                before.last_error != last_sync_status_.last_error;
            if (route_ == SettingsRoute::Devices) {
              RefreshClipboardSnapshot();
              if (!SamePeerList(before_peers, peers_) ||
                  before.sync_clipboard != last_sync_status_.sync_clipboard ||
                  before.auto_write != last_sync_status_.auto_write ||
                  before.phase != last_sync_status_.phase ||
                  before.device_id != last_sync_status_.device_id) {
                changed = true;
              }
            } else {
              auto history = sync_service_->GetClipboardHistory();
              if (history.size() != history_.size() ||
                  (!history.empty() &&
                   !history_.empty() &&
                   (history.front().message_id != history_.front().message_id ||
                    history.front().text != history_.front().text))) {
                history_ = std::move(history);
                changed = true;
              }
            }
            bool editing_search = false;
            HWND focused = GetFocus();
            for (const auto& widget : widgets_) {
              if (widget.hwnd == focused && widget.kind == WidgetKind::Edit &&
                  IsSearchEditCommand(widget.command)) {
                editing_search = true;
                break;
              }
            }
            if (changed && !editing_search) {
              Relayout();
            }
          }
        }
        return 0;
      }
      break;
    case WM_DPICHANGED: {
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      if (suggested) {
        SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left,
                     suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      }
      UpdateDpi();
      ApplyWindowTheme();
      LayoutSidebar();
      Relayout();
      return 0;
    }
    case WM_SETTINGCHANGE: {
      const bool next_dark = IsDark();
      if (next_dark != dark_) {
        ApplyWindowTheme();
        LayoutSidebar();
        Relayout();
      }
      return 0;
    }
    case WM_CLOSE:
      Hide();
      return 0;
    case kMsgSettingsRelayout:
      Relayout();
      return 0;
    case kMsgSettingsMoveFocus:
      MoveWidgetFocus(reinterpret_cast<HWND>(wparam), lparam != 0);
      return 0;
    case kMsgSettingsSharedManager: {
      if (!destroying_ && hwnd_) {
        OpenBatchDeleteManager();
        if (!destroying_ && shared_webview_) {
          std::string reload_error;
          appearance_.Reload(reload_error);
          draft_ = appearance_.snapshot();
          draft_dirty_ = false;
          shared_pending_style_.clear();
          shared_webview_->NotifyRefresh();
        }
      }
      return 0;
    }
    default:
      break;
  }
  return DefWindowProcW(hwnd_, message, wparam, lparam);
}

LRESULT SettingsWindowImpl::OnContentMessage(UINT message, WPARAM wparam,
                                             LPARAM lparam) {
  switch (message) {
    case WM_SIZE:
      if (wparam != SIZE_MINIMIZED && hwnd_) {
        PostMessageW(hwnd_, kMsgSettingsRelayout, 0, 0);
      }
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT paint = {};
      HDC hdc = BeginPaint(content_hwnd_, &paint);
      RenderContent(hdc);
      EndPaint(content_hwnd_, &paint);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_DRAWITEM: {
      auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
      if (draw) {
        auto it = std::find_if(widgets_.begin(), widgets_.end(),
                               [&](const Widget& widget) {
                                 return widget.id ==
                                        static_cast<int>(draw->CtlID);
                               });
        if (it != widgets_.end()) {
          DrawWidget(*it, draw);
          return TRUE;
        }
      }
      return TRUE;
    }
    case WM_COMMAND:
      OnCommand(LOWORD(wparam), HIWORD(wparam),
                reinterpret_cast<HWND>(lparam));
      return 0;
    case WM_VSCROLL: {
      SCROLLINFO info = {};
      info.cbSize = sizeof(info);
      info.fMask = SIF_ALL;
      GetScrollInfo(content_hwnd_, SB_VERT, &info);
      int position = info.nPos;
      switch (LOWORD(wparam)) {
        case SB_LINEUP:
          position -= S(36);
          break;
        case SB_LINEDOWN:
          position += S(36);
          break;
        case SB_PAGEUP:
          position -= static_cast<int>(info.nPage);
          break;
        case SB_PAGEDOWN:
          position += static_cast<int>(info.nPage);
          break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
          position = info.nTrackPos;
          break;
        case SB_TOP:
          position = 0;
          break;
        case SB_BOTTOM:
          position = info.nMax;
          break;
        default:
          break;
      }
      ScrollTo(position);
      return 0;
    }
    case WM_MOUSEWHEEL: {
      const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
      ScrollTo(scroll_y_ - (delta / WHEEL_DELTA) * S(52));
      return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC hdc = reinterpret_cast<HDC>(wparam);
      SetTextColor(hdc, Colors().text);
      SetBkColor(hdc, Colors().field_bg);
      return reinterpret_cast<LRESULT>(
          cached_field_brush_ ? cached_field_brush_
                              : GetStockObject(WHITE_BRUSH));
    }
    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wparam);
      SetTextColor(hdc, Colors().text);
      SetBkColor(hdc, Colors().window);
      return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
    }
    default:
      break;
  }
  return DefWindowProcW(content_hwnd_, message, wparam, lparam);
}

void SettingsWindowImpl::BuildCurrentPage() {
  const ui::UiColors colors = Colors();
  RECT content_client = {};
  GetClientRect(content_hwnd_, &content_client);
  const int content_pixel_width =
      static_cast<int>(content_client.right - content_client.left);
  const int logical_h = MulDiv(
      static_cast<int>(content_client.bottom - content_client.top), 96,
      static_cast<int>(dpi_));
  const int logical_client_width =
      MulDiv(content_pixel_width, 96, static_cast<int>(dpi_));
  header_rect_ = {0, 0, content_pixel_width, S(kHeaderLogicalHeight)};

  const std::wstring title =
      route_ == SettingsRoute::Appearance
          ? (advanced_view_ ? Tr(L"Advanced settings", L"高级设置")
                            : Tr(L"Appearance & skins", L"外观与皮肤"))
      : route_ == SettingsRoute::Rules
          ? Tr(L"Input rules", L"输入规则")
      : route_ == SettingsRoute::Dictionaries
          ? Tr(L"Dictionaries", L"词库管理")
      : route_ == SettingsRoute::ClipboardHistory ||
                route_ == SettingsRoute::Devices
          ? Tr(L"Clipboard", L"剪贴板")
          : Tr(L"Settings", L"设置");
  if (route_ == SettingsRoute::Appearance && advanced_view_) {
    AddButton("appearance:common",
              Tr(L"Back to common settings", L"返回常用设置"), {32, 14, 142, 36},
              WidgetStyle::Link, Tr(L"‹ Common", L"‹ 常用设置"), {}, false, false,
              {}, true);
    Label(title, {150, 14, 460, 38}, 16, colors.text,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD, false);
  } else {
    Label(title, {32, 22, 440, 56}, 22, colors.text,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD, false);
  }

  Label(Tr(L"RimeFlow", L"行云笺"), {32, 58, 300, 76}, 11, colors.secondary,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_NORMAL, false);
  Line(0, logical_client_width, kHeaderLogicalHeight - 1, colors.hairline,
       false);

  const int footer_top = logical_h - kFooterLogicalHeight;
  Line(0, logical_client_width, footer_top, colors.hairline, false);
  body_ops_.clear();
  int y = 10;
  const int content_x = 32;
  const int content_width =
      std::max(S(360), content_pixel_width - S(64));
  // Page builders receive logical width; client width can be fractional at
  // high DPI, so convert after subtracting margins.
  const int logical_content_width =
      std::max(360, MulDiv(content_width, 96, static_cast<int>(dpi_)));

  switch (route_) {
    case SettingsRoute::Appearance:
      if (advanced_view_) {
        BuildAppearanceAdvanced(content_x, logical_content_width, y);
      } else {
        BuildAppearancePage(content_x, logical_content_width, y);
      }
      break;
    case SettingsRoute::Rules:
      BuildRulesPage(content_x, logical_content_width, y);
      break;
    case SettingsRoute::Dictionaries:
      BuildDictionariesPage(content_x, logical_content_width, y);
      break;
    case SettingsRoute::ClipboardHistory:
      BuildClipboardPage(content_x, logical_content_width, y);
      break;
    case SettingsRoute::Devices:
      BuildDevicesPage(content_x, logical_content_width, y);
      break;
    default:
      break;
  }
  content_height_ = S(y + 18);
  // Ensure the viewport is tall enough to scroll the full content.
  const int viewport = std::max(
      1, static_cast<int>(content_client.bottom) - S(kHeaderLogicalHeight) -
             S(kFooterLogicalHeight));
  if (content_height_ < viewport) {
    content_height_ = viewport;
  }

  // Footer controls are created fixed so they stay reachable while content
  // scrolls. Page-specific footer content is filled by the page builders only
  // for the left/right text; buttons live here.
  const RECT cancel_rect = {logical_client_width - 208, footer_top + 14,
                            logical_client_width - 124, footer_top + 44};
  const RECT apply_rect = {logical_client_width - 114, footer_top + 14,
                           logical_client_width - 32, footer_top + 44};
  if (route_ == SettingsRoute::Appearance) {
    AddButton("appearance:restore",
              Tr(L"Restore defaults", L"恢复默认"), {32, footer_top + 12, 158, footer_top + 42},
              WidgetStyle::Link, Tr(L"↺ Restore defaults", L"↺ 恢复默认"), {},
              false, false, {}, true);
    AddButton("appearance:cancel", Tr(L"Cancel", L"取消"), cancel_rect,
              WidgetStyle::Ghost, Tr(L"取消", L"取消"), {}, false,
              !draft_dirty_, {}, true);
    AddButton("appearance:apply", Tr(L"Apply", L"应用"), apply_rect,
              WidgetStyle::Primary,
              draft_dirty_ ? Tr(L"Apply", L"应用") : Tr(L"Applied", L"已应用"),
              {}, false, !draft_dirty_, {}, true);
    if (!appearance_status_.empty()) {
      Label(ui::Widen(appearance_status_),
            {logical_client_width - 470, footer_top + 10,
             logical_client_width - 190, footer_top + 44},
            11,
            appearance_error_.empty() ? colors.success : colors.destructive,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE, FW_NORMAL, false);
    }
  } else if (route_ == SettingsRoute::Rules) {
    Label(Tr(L"Rules are saved automatically and apply immediately.",
             L"规则自动保存，即时生效。"),
          {32, footer_top + 14, 500, footer_top + 44}, 11, colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_NORMAL, false);
    Label(!rules_status_.empty() ? ui::Widen(rules_status_) : L"",
          {logical_client_width - 356, footer_top + 12,
           logical_client_width - 32, footer_top + 44}, 11,
          rules_status_error_ ? colors.destructive : colors.secondary,
          DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, FW_NORMAL,
          false);
  } else if (route_ == SettingsRoute::Dictionaries) {
    const std::wstring message =
        dict_status_.empty()
            ? Tr(L"Changes deploy automatically after saving.",
                 L"扩展词库随应用内置，个人词库单独同步；更改后自动部署。")
            : ui::Widen(dict_status_);
    Label(message, {32, footer_top + 14, logical_client_width - 180,
                    footer_top + 44},
          11,
          dict_status_error_ ? colors.destructive : colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, FW_NORMAL,
          false);
    AddButton("dict:folder", Tr(L"Open dictionary folder", L"打开词库目录"),
              {logical_client_width - 170, footer_top + 12,
               logical_client_width - 32, footer_top + 42},
              WidgetStyle::Link, Tr(L"Open folder", L"打开词库目录"), {}, false,
              false, {}, true);
  } else {
    std::wstring footer_status =
        route_ == SettingsRoute::Devices ? ui::Widen(device_status_)
                                         : ui::Widen(clipboard_status_);
    const bool footer_error =
        route_ == SettingsRoute::Devices ? device_status_error_
                                         : clipboard_status_error_;
    if (footer_status.empty()) {
      if (!sync_service_) {
        footer_status = Tr(L"Sync unavailable", L"同步服务不可用");
      } else if (!last_sync_status_.core_loaded) {
        footer_status = Tr(L"Sync core missing", L"同步核心未就绪");
      } else if (last_sync_status_.fatal_auth_error) {
        footer_status = Tr(L"Device unauthorized", L"设备未授权");
      } else if (last_sync_status_.device_id.empty()) {
        footer_status = Tr(L"Not paired", L"尚未配对设备");
      } else if (!last_sync_status_.sync_clipboard) {
        footer_status = Tr(L"Clipboard sync is off", L"剪贴板同步已关闭");
      } else if (last_sync_status_.direct_peer_count > 0) {
        footer_status = std::to_wstring(last_sync_status_.direct_peer_count) +
                        Tr(L" devices · LAN direct", L" 台设备 · 局域网直连");
      } else if (last_sync_status_.phase == "ready") {
        footer_status =
            std::to_wstring(last_sync_status_.peer_count) +
            Tr(L" devices · connected", L" 台设备 · 已连接");
      } else if (last_sync_status_.server_url.empty()) {
        footer_status = Tr(L"Waiting for devices on the same Wi-Fi",
                           L"等待同一 Wi-Fi 下的设备");
      } else {
        footer_status = Tr(L"Reconnecting…", L"正在重新连接…");
      }
    }
    Label(footer_status,
          {32, footer_top + 14, logical_client_width - 180, footer_top + 44},
          11,
          footer_error ? colors.destructive : colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, FW_NORMAL,
          false);
    if (route_ == SettingsRoute::ClipboardHistory ||
        route_ == SettingsRoute::Devices) {
      AddButton("clip:reconnect",
                Tr(L"Reconnect", L"重新连接"),
                {logical_client_width - 136, footer_top + 12,
                 logical_client_width - 32, footer_top + 42},
                WidgetStyle::Link, Tr(L"⟳ Reconnect", L"⟳ 重新连接"), {}, false,
                !sync_service_ || !sync_service_->IsCoreLoaded() ||
                    !last_sync_status_.sync_clipboard,
                {}, true);
    }
  }
}

// Forward declarations implemented in the page translation units.
void AppendRunningApplicationPicker(HWND owner, SettingsWindowImpl* self);

namespace {

LRESULT CALLBACK PortalProc(HWND hwnd, UINT message, WPARAM wparam,
                            LPARAM lparam) {
  if (message == kMsgOpenSettingsRoute) {
    const auto route = static_cast<SettingsRoute>(wparam);
    ShowSettingsCenter(route);
    return 0;
  }
  if (message == kMsgSettingsAsyncResult) {
    if (g_settings_window) {
      g_settings_window->HandleAsyncResult(static_cast<int>(wparam), 0, lparam);
    }
    return 0;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

bool InitializeSettingsPortal(sync::SyncService* service, HINSTANCE instance) {
  {
    std::lock_guard<std::mutex> lock(g_portal_mutex);
    if (g_portal_hwnd) {
      if (g_settings_window) {
        g_settings_window->sync_service_ = service;
      }
      return true;
    }
  }
  WNDCLASSEXW cls = {};
  cls.cbSize = sizeof(cls);
  cls.lpfnWndProc = PortalProc;
  cls.hInstance = instance;
  cls.lpszClassName = kPortalClass;
  RegisterClassExW(&cls);
  HWND portal = CreateWindowExW(0, kPortalClass, L"", 0, 0, 0, 0, 0,
                                HWND_MESSAGE, nullptr, instance, nullptr);
  if (!portal) {
    return false;
  }
  SettingsRoute pending = SettingsRoute::Appearance;
  bool has_pending = false;
  {
    std::lock_guard<std::mutex> lock(g_portal_mutex);
    g_portal_hwnd = portal;
    pending = g_pending_route;
    has_pending = g_has_pending_route;
    g_has_pending_route = false;
  }
  if (!g_settings_window) {
    g_settings_window = new SettingsWindowImpl(instance, service);
  } else {
    g_settings_window->sync_service_ = service;
  }
  if (has_pending) {
    ShowSettingsCenter(pending);
  }
  return true;
}

void ShutdownSettingsPortal() {
  if (g_settings_window) {
    auto* window = g_settings_window;
    g_settings_window = nullptr;
    window->Destroy();
    delete window;
  }
  if (g_portal_hwnd) {
    HWND portal = nullptr;
    {
      std::lock_guard<std::mutex> lock(g_portal_mutex);
      portal = g_portal_hwnd;
      g_portal_hwnd = nullptr;
    }
    if (portal) {
      MSG pending = {};
      while (PeekMessageW(&pending, portal, kMsgSettingsAsyncResult,
                          kMsgSettingsAsyncResult, PM_REMOVE)) {
        switch (pending.wParam) {
          case 1:
            delete reinterpret_cast<DictionaryApplyThreadResult*>(
                pending.lParam);
            break;
          case 2:
            delete reinterpret_cast<DeviceRefreshResult*>(pending.lParam);
            break;
          case 3:
            delete reinterpret_cast<ResetPairingResult*>(pending.lParam);
            break;
          case 4:
            delete reinterpret_cast<AppearanceApplyThreadResult*>(
                pending.lParam);
            break;
          default:
            delete reinterpret_cast<char*>(pending.lParam);
            break;
        }
      }
    }
    DestroyWindow(portal);
  }
}

bool RequestOpenSettings(SettingsRoute route) {
  HWND portal = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_portal_mutex);
    portal = g_portal_hwnd;
    if (!portal) {
      g_pending_route = route;
      g_has_pending_route = true;
      return true;
    }
  }
  return PostMessageW(portal, kMsgOpenSettingsRoute,
                      static_cast<WPARAM>(route), 0) != FALSE;
}

bool PostSettingsAsyncResult(int kind, void* payload) {
  HWND portal = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_portal_mutex);
    portal = g_portal_hwnd;
  }
  if (!portal) {
    return false;
  }
  return PostMessageW(portal, kMsgSettingsAsyncResult, static_cast<WPARAM>(kind),
                      reinterpret_cast<LPARAM>(payload)) != FALSE;
}

bool ShowSettingsCenter(SettingsRoute route) {
  if (!g_settings_window && g_portal_hwnd) {
    g_settings_window = new SettingsWindowImpl(GetModuleHandleW(nullptr),
                                               nullptr);
  }
  if (!g_settings_window) {
    return false;
  }
  return g_settings_window->Show(route);
}

void SettingsWindowImpl::HandleAsyncResult(int kind, WPARAM, LPARAM lparam) {
  (void)kind;
  if (!lparam) {
    return;
  }
  // The only asynchronous paths currently post heap-owned result records.
  // Each page implementation handles its own result by posting a dedicated
  // notification before invoking this common entry point.
  switch (kind) {
    case 4: {
      std::unique_ptr<AppearanceApplyThreadResult> result(
          reinterpret_cast<AppearanceApplyThreadResult*>(lparam));
      if (result->shared_request) {
        HandleSharedApplyResult(std::move(result));
        break;
      }
      appearance_status_ = result->status;
      appearance_error_ = result->ok ? std::string() : result->error;
      Relayout();
      break;
    }
    case 1:
      HandleDictionaryAsync(std::unique_ptr<DictionaryApplyThreadResult>(
          reinterpret_cast<DictionaryApplyThreadResult*>(lparam)));
      break;
    case 2:
      HandleDeviceRefresh(std::unique_ptr<DeviceRefreshResult>(
          reinterpret_cast<DeviceRefreshResult*>(lparam)));
      break;
    case 3:
      HandleResetPairing(
          std::unique_ptr<ResetPairingResult>(
              reinterpret_cast<ResetPairingResult*>(lparam)));
      break;
    default:
      delete reinterpret_cast<char*>(lparam);
      break;
  }
}

void SettingsWindowImpl::BeginBackgroundOperation() {
  background_ops_.fetch_add(1, std::memory_order_acq_rel);
}

void SettingsWindowImpl::EndBackgroundOperation() {
  {
    std::lock_guard<std::mutex> lock(background_mutex_);
    background_ops_.fetch_sub(1, std::memory_order_acq_rel);
  }
  background_cv_.notify_all();
}

void SettingsWindowImpl::WaitForBackgroundOperations() {
  std::unique_lock<std::mutex> lock(background_mutex_);
  background_cv_.wait(lock, [this]() {
    return background_ops_.load(std::memory_order_acquire) == 0;
  });
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
