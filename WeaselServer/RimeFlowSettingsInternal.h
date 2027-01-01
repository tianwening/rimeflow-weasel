#pragma once

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSettingsWindow.h"

#include <windows.h>

#include <atomic>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <RimeFlowAppRules.h>

#include "RimeFlowAppearanceSession.h"
#include "RimeFlowJson.h"
#include "RimeFlowManagedDictionary.h"
#include "RimeFlowSettingsTheme.h"
#include "RimeFlowSettingsVisual.h"
#include "RimeFlowSettingsWebView.h"
#include "RimeFlowSyncService.h"

namespace rimeflow {
namespace settings {

constexpr UINT kMsgOpenSettingsRoute = WM_APP + 0x61;
constexpr UINT kMsgSettingsAsyncResult = WM_APP + 0x62;
constexpr UINT kMsgSettingsRelayout = WM_APP + 0x63;
constexpr UINT kMsgSettingsMoveFocus = WM_APP + 0x64;
constexpr UINT kMsgSettingsSharedManager = WM_APP + 0x65;
constexpr UINT_PTR kSettingsStatusTimer = 0x81;
constexpr UINT_PTR kSettingsSearchTimer = 0x82;

bool PostSettingsAsyncResult(int kind, void* payload);

enum class WidgetKind {
  Button,
  Edit,
  Combo,
};

enum class WidgetStyle {
  Default,
  Primary,
  Danger,
  Ghost,
  Link,
  Segment,
  SegmentFirst,
  SegmentLast,
  ThemeCard,
  AddCard,
  SwitchRow,
  CheckRow,
  TriRow,
  Nav,
  Status,
  Swatch,
  Tab,
};

struct Widget {
  HWND hwnd = nullptr;
  int id = 0;
  WidgetKind kind = WidgetKind::Button;
  WidgetStyle style = WidgetStyle::Default;
  std::string command;
  std::string auxiliary;
  std::wstring label;
  std::wstring sublabel;
  RECT rect = {};
  bool checked = false;
  bool marked = false;
  int check_state = 0;  // 0 unchecked, 1 checked, 2 mixed
  bool disabled = false;
  bool focused_border = false;
  COLORREF surface = CLR_INVALID;
  int label_weight = FW_NORMAL;
  std::vector<std::wstring> options;
};

struct PaintOp {
  enum class Kind {
    Fill,
    Round,
    Line,
    Text,
    Circle,
  };
  Kind kind = Kind::Fill;
  RECT rect = {};
  COLORREF fill = RGB(255, 255, 255);
  COLORREF border = RGB(0, 0, 0);
  COLORREF text = RGB(0, 0, 0);
  std::wstring value;
  int font_size = 13;
  int weight = FW_NORMAL;
  int radius = 0;
  int border_width = 1;
  UINT text_format = DT_LEFT | DT_VCENTER | DT_SINGLELINE;
  bool dashed = false;
};

struct RunningApplication {
  std::wstring app_id;
  std::wstring display_name;
};

struct AppearanceApplyThreadResult {
  bool ok = false;
  std::string error;
  std::string status;
  std::wstring focus_id;
  bool shared_request = false;
  int64_t request_id = 0;
};

struct DictionaryApplyThreadResult {
  bool ok = false;
  std::string error;
  bool deploy_failed = false;
};

struct DeviceRefreshResult {
  bool ok = false;
  std::string error;
  std::vector<sync::PeerInfo> peers;
};

struct ResetPairingResult {
  bool ok = false;
  std::string error;
};

class SettingsWindowImpl {
 public:
  SettingsWindowImpl(HINSTANCE instance, sync::SyncService* service);
  ~SettingsWindowImpl();

  bool Create();
  void Destroy();
  bool Show(SettingsRoute route);
  void Hide();
  HWND hwnd() const { return hwnd_; }

 public:
  friend LRESULT CALLBACK SettingsWindowProc(HWND, UINT, WPARAM, LPARAM);
  friend LRESULT CALLBACK SettingsContentProc(HWND, UINT, WPARAM, LPARAM);

  LRESULT OnWindowMessage(UINT message, WPARAM wparam, LPARAM lparam);
  LRESULT OnContentMessage(UINT message, WPARAM wparam, LPARAM lparam);

  int S(int logical_pixels) const;
  ui::UiColors Colors() const;
  bool IsDark();

 public:
  void UpdateDpi();
  void ApplyWindowTheme();
  void CreateSidebarControls();
  void LayoutSidebar();
  void DrawSidebar(HDC hdc);
  void DrawNavWidget(const Widget& widget, DRAWITEMSTRUCT* draw);
  void UpdateNavSelection();
  void RefreshSyncStatus();

  void SelectRoute(SettingsRoute route);
  void Relayout();
  void ClearWidgets();
  void RenderContent(HDC hdc);
  void DrawPaintOp(HDC hdc, const PaintOp& op);
  void DrawWidget(const Widget& widget, DRAWITEMSTRUCT* draw);
  void OnCommand(WORD id, WORD notification, HWND control);
  void DispatchButton(const Widget& widget);
  void PositionWidgets();
  void ScrollTo(int position);
  void EnsureWidgetVisible(const Widget& widget);
  void MoveWidgetFocus(HWND from, bool reverse);
  void RestoreFocus(const std::wstring& focus_id);
  void ShowError(const std::wstring& title, const std::string& message);
  void SetPageStatus(const std::string& message, bool error = false);

  Widget& AddButton(const std::string& command,
                    const std::wstring& accessible_name,
                    RECT logical_rect,
                    WidgetStyle style = WidgetStyle::Default,
                    const std::wstring& label = {},
                    const std::wstring& sublabel = {},
                    bool checked = false,
                    bool disabled = false,
                    const std::string& auxiliary = {},
                    bool fixed = false);
  Widget& AddSegment(const std::string& command_prefix,
                     int index,
                     const std::wstring& label,
                     RECT logical_rect,
                     bool selected,
                     bool first,
                     bool last,
                     bool disabled = false,
                     bool fixed = false);
  Widget& AddToggle(const std::string& command,
                    const std::wstring& label,
                    const std::wstring& sublabel,
                    RECT logical_rect,
                    bool checked,
                    bool disabled = false,
                    bool fixed = false);
  Widget& AddTriRow(const std::string& command,
                    const std::wstring& label,
                    const std::wstring& sublabel,
                    RECT logical_rect,
                    int check_state,
                    bool disabled = false,
                    const std::string& auxiliary = {});
  Widget& AddEdit(const std::string& command,
                  const std::wstring& accessible_name,
                  const std::wstring& value,
                  RECT logical_rect,
                  const std::string& auxiliary = {},
                  bool disabled = false,
                  bool read_only = false,
                  bool fixed = false);
  Widget& AddCombo(const std::string& command,
                   const std::wstring& accessible_name,
                   const std::vector<std::wstring>& options,
                   int selected,
                   RECT logical_rect,
                   const std::string& auxiliary = {},
                   bool disabled = false,
                   bool fixed = false);

  void Fill(RECT rect, COLORREF color, bool body = true);
  void Round(RECT rect,
             int radius,
             COLORREF fill,
             COLORREF border,
             int border_width = 1,
             bool dashed = false,
             bool body = true);
  void Line(int x1, int x2, int y, COLORREF color, bool body = true);
  void Label(const std::wstring& text,
             RECT rect,
             int size,
             COLORREF color,
             UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE,
             int weight = FW_NORMAL,
             bool body = true);
  void Circle(RECT rect, COLORREF fill, bool body = true);
  std::wstring Tr(const wchar_t* english, const wchar_t* chinese) const;
  bool English() const;

 private:
  void BuildCurrentPage();
  void BuildAppearancePage(int x, int width, int& y);
  void BuildAppearanceAdvanced(int x, int width, int& y);
  void BuildThemeColorEditor(int x, int width, int& y);
  void BuildRulesPage(int x, int width, int& y);
  void BuildDictionariesPage(int x, int width, int& y);
  void BuildClipboardPage(int x, int width, int& y);
  void BuildDevicesPage(int x, int width, int& y);
  void DrawPreview(HDC hdc, RECT rect, bool large);
  RECT preview_rect_ = {};
  bool has_preview_ = false;

  bool EnsureAppearance(bool reload);
  void RefreshAppearanceDraftFromSession(bool keep_draft);
  void ApplyAppearance();
  void CancelAppearance();
  void RestoreAppearanceDefaults();
  void SelectTheme(const std::string& identifier);
  const ThemeRecord* CurrentTheme() const;
  void CreateThemeFromCurrent();
  void RenameCurrentTheme();
  void DeleteCurrentTheme();
  void OpenThemeFolder();
  void OpenBatchDeleteManager();
  void ConfirmDeleteThemes(const std::vector<ThemeDeleteTarget>& targets,
                           SettingsRoute return_route);
  void ExecuteThemeDelete(const std::vector<ThemeDeleteTarget>& targets);
  void ApplyThemeColorChange(const std::string& key,
                             const std::string& value,
                             bool dark,
                             bool pick_color);
  void EditNumberStyle(const std::string& key, const std::wstring& value);

  bool EnsureRules(bool reload);
  void SaveRules();
  void OpenRunningAppPicker();
  void LoadRunningApplications();
  void SetRuleMode(const std::string& app_id, int mode_index);
  void ClearRuleOverride(const std::string& app_id);
  void RemoveRule(const std::string& app_id);

  bool EnsureDictionaries(bool reload);
  void ToggleDictionaryScope(const std::set<std::string>& ids, bool enable);
  void SaveDictionarySelection();
  void ApplyDictionariesAsync(const std::set<std::string>& enabled);
  void HandleDictionaryAsync(std::unique_ptr<DictionaryApplyThreadResult> result);
  void OpenDictionaryFolder();

  bool EnsureClipboard(bool reload);
  bool RefreshClipboardSnapshot();
  void ToggleClipboardSync();
  void ToggleClipboardAutoWrite();
  void ReconnectClipboard();
  void CopyHistoryEntry(size_t index);
  void ShowInviteDialog();
  void ShowJoinDialog();
  void RevokeDevice(const std::string& device_id,
                    const std::wstring& display_name);
  void RefreshDevicesAsync();
  void HandleDeviceRefresh(std::unique_ptr<DeviceRefreshResult> result);
  void ConfirmResetPairing();
  void ResetPairingAsync();
  void HandleResetPairing(std::unique_ptr<ResetPairingResult> result);

  void BeginBackgroundOperation();
  void EndBackgroundOperation();
  void WaitForBackgroundOperations();

  // Shared WebView appearance page
  void EnsureSharedSettingsWebView();
  bool SharedSettingsReady() const;
  bool IsSharedAppearanceActive() const;
  void UpdateSharedAppearanceSurface();
  void UpdateSharedWebViewBounds();
  void OnSharedSettingsReady();
  void EnterSharedAdvanced();
  void HandleSharedSettingsMessage(const std::string& message);
  void HandleSharedApplyResult(
      std::unique_ptr<AppearanceApplyThreadResult> result);
  bool ReloadSharedAppearance(std::string& error);
  std::map<std::string, std::string> SharedEffectiveStyleValues() const;
  json::Value BuildSharedSettingsStateValue();
  json::Value BuildSharedDefaultsValue();
  json::Value SharedCreateTheme(const json::Value& params);
  json::Value SharedUpdateTheme(const json::Value& params);
  json::Value SharedDeleteTheme(const json::Value& params);
  void StartSharedApply(const json::Value& params, int64_t id);
  void SendSharedOk(int64_t id, const std::string& result_json);
  void SendSharedError(int64_t id, const std::string& error);

 public:
  void HandleAsyncResult(int kind, WPARAM wparam, LPARAM lparam);

  HINSTANCE instance_ = nullptr;
  sync::SyncService* sync_service_ = nullptr;
  HWND hwnd_ = nullptr;
  HWND content_hwnd_ = nullptr;
  HWND portal_hwnd_ = nullptr;
  UINT dpi_ = 96;
  bool dark_ = false;
  HBRUSH cached_field_brush_ = nullptr;
  HFONT body_font_ = nullptr;
  HFONT small_font_ = nullptr;
  HFONT title_font_ = nullptr;
  HICON brand_icon_ = nullptr;
  std::array<HWND, 5> nav_hwnds_ = {};
  std::array<std::wstring, 5> nav_labels_;
  SettingsRoute route_ = SettingsRoute::Appearance;

  std::vector<PaintOp> fixed_ops_;
  std::vector<PaintOp> body_ops_;
  std::vector<Widget> widgets_;
  RECT header_rect_ = {};
  RECT body_rect_ = {};
  RECT footer_rect_ = {};
  int content_height_ = 0;
  int scroll_y_ = 0;
  int client_w_ = 0;
  int client_h_ = 0;
  int next_widget_id_ = 2000;
  bool relayout_scheduled_ = false;
  bool destroying_ = false;
  std::wstring pending_focus_id_;

  // Appearance
  AppearanceSession appearance_;
  bool appearance_initialized_ = false;
  bool appearance_available_ = false;
  bool draft_dirty_ = false;
  bool advanced_view_ = false;
  std::string appearance_error_;
  std::string appearance_status_;
  AppearanceSnapshot draft_;
  int advanced_tab_ = 0;
  bool show_color_editor_ = false;
  bool color_editor_dark_ = false;
  std::string selected_color_key_;
  bool preview_large_ = false;
  std::vector<ThemeDeleteTarget> last_delete_targets_;

  // Shared WebView appearance page
  std::shared_ptr<SharedSettingsWebView> shared_webview_;
  bool shared_webview_started_ = false;
  std::map<std::string, std::string> shared_pending_style_;


  // Rules
  bool rules_initialized_ = false;
  AppRulesStore rules_;
  std::wstring rules_search_;
  std::string rules_status_;
  bool rules_status_error_ = false;
  std::vector<RunningApplication> running_apps_;

  // Dictionaries
  bool dictionaries_initialized_ = false;
  bool dict_available_ = false;
  bool dict_expansion_initialized_ = false;
  dictionary::Catalog dict_catalog_;
  std::set<std::string> dict_enabled_;
  std::set<std::string> dict_expanded_groups_;
  std::set<std::string> dict_expanded_sections_;
  std::wstring dict_search_;
  std::string dict_status_;
  bool dict_status_error_ = false;
  bool dict_unmanaged_override_ = false;
  std::string dict_error_;
  bool dict_busy_ = false;

  // Clipboard / devices
  bool clipboard_initialized_ = false;
  std::wstring clip_search_;
  std::string clipboard_status_;
  bool clipboard_status_error_ = false;
  std::vector<sync::ClipboardHistoryEntry> history_;
  std::vector<sync::PeerInfo> peers_;
  std::wstring device_search_;
  std::string device_status_;
  bool device_status_error_ = false;
  bool device_refreshing_ = false;
  bool device_reset_busy_ = false;

  std::atomic<int> background_ops_{0};
  std::mutex background_mutex_;
  std::condition_variable background_cv_;

  DWORD last_sync_poll_ = 0;
  sync::SyncStatusSnapshot last_sync_status_;
};

RECT MapRect(const SettingsWindowImpl* self, RECT rect, bool fixed);

bool PromptForText(SettingsWindowImpl* owner,
                   const std::wstring& title,
                   const std::wstring& description,
                   const std::wstring& initial,
                   std::wstring& result);
bool RunThemeBatchManager(SettingsWindowImpl* owner,
                          std::set<std::string> initial_selection,
                          std::vector<ThemeDeleteTarget>& targets);
bool RunDeleteConfirmation(SettingsWindowImpl* owner,
                           const std::vector<ThemeDeleteTarget>& targets);
void AppendRunningApplicationPicker(HWND owner, SettingsWindowImpl* self);

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
