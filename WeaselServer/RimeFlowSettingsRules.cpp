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
#include <cwctype>
#include <map>
#include <string>
#include <vector>

#include <WeaselUtility.h>

namespace rimeflow {
namespace settings {

namespace {

std::wstring Lowercase(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value;
}

std::wstring ExeNameFromPath(const std::wstring& path) {
  const size_t separator = path.find_last_of(L"\\/");
  return separator == std::wstring::npos ? path : path.substr(separator + 1);
}

struct EnumAppsContext {
  std::map<std::wstring, std::wstring> apps;
};

BOOL CALLBACK EnumRunningAppsProc(HWND hwnd, LPARAM l_param) {
  auto* context = reinterpret_cast<EnumAppsContext*>(l_param);
  if (!context || !IsWindowVisible(hwnd)) {
    return TRUE;
  }
  if (GetWindowTextLengthW(hwnd) <= 0) {
    return TRUE;
  }
  WCHAR title[256] = {0};
  GetWindowTextW(hwnd, title, _countof(title));
  if (!title[0]) {
    return TRUE;
  }
  DWORD process_id = 0;
  GetWindowThreadProcessId(hwnd, &process_id);
  if (!process_id || process_id == GetCurrentProcessId()) {
    return TRUE;
  }
  HANDLE process =
      OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id);
  if (!process) {
    return TRUE;
  }
  WCHAR path[1024] = {0};
  DWORD path_length = _countof(path);
  const BOOL got_path =
      QueryFullProcessImageNameW(process, 0, path, &path_length);
  CloseHandle(process);
  if (!got_path) {
    return TRUE;
  }
  const std::wstring app_id = Lowercase(ExeNameFromPath(path));
  if (app_id.empty()) {
    return TRUE;
  }
  std::wstring& label = context->apps[app_id];
  if (label.empty()) {
    label = std::wstring(title) + L" (" + app_id + L")";
  }
  return TRUE;
}

std::wstring RuleModeText(bool has_rule, AppInputMode mode, bool english) {
  if (!has_rule) {
    return english ? L"Default" : L"默认";
  }
  if (mode == AppInputMode::English) {
    return english ? L"English" : L"英文";
  }
  return english ? L"Chinese" : L"中文";
}

bool MatchesSearch(const AppRuleEntry& entry,
                   const std::wstring& query,
                   bool english) {
  if (query.empty()) {
    return true;
  }
  if (Lowercase(entry.app_id).find(query) != std::wstring::npos) {
    return true;
  }
  const std::wstring mode =
      Lowercase(RuleModeText(entry.has_rule, entry.rule_mode, english));
  if (mode.find(query) != std::wstring::npos) {
    return true;
  }
  if (entry.has_override) {
    const std::wstring override_mode =
        Lowercase(RuleModeText(true, entry.override_mode, english));
    if (override_mode.find(query) != std::wstring::npos) {
      return true;
    }
  }
  return false;
}

void PersistRules(SettingsWindowImpl* owner, const std::string& success_text) {
  if (owner->rules_.Save()) {
    owner->rules_status_ = success_text;
    owner->rules_status_error_ = false;
  } else {
    owner->rules_ = AppRulesStore::Load();
    owner->rules_status_ = "保存失败，已恢复上次保存的设置";
    owner->rules_status_error_ = true;
  }
  owner->Relayout();
}

void CentreOnOwner(HWND hwnd, HWND owner) {
  RECT target = {};
  if (owner && IsWindow(owner)) {
    GetWindowRect(owner, &target);
  } else {
    GetWindowRect(GetDesktopWindow(), &target);
  }
  RECT self = {};
  GetWindowRect(hwnd, &self);
  const int width = self.right - self.left;
  const int height = self.bottom - self.top;
  SetWindowPos(hwnd, nullptr,
               target.left + (target.right - target.left - width) / 2,
               target.top + (target.bottom - target.top - height) / 2, 0, 0,
               SWP_NOSIZE | SWP_NOZORDER);
}

void RunPickerModal(HWND hwnd, HWND owner) {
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

struct AppPickerState {
  SettingsWindowImpl* owner = nullptr;
  HWND hwnd = nullptr;
  HWND search = nullptr;
  HWND list = nullptr;
  HWND chinese = nullptr;
  HWND english = nullptr;
  HWND cancel = nullptr;
  std::vector<RunningApplication> filtered;
  int chosen_mode = 0;  // 1 Chinese, 2 English
  std::wstring chosen_app;
  bool accepted = false;
};

void PickerPopulate(AppPickerState& state) {
  if (!state.list) {
    return;
  }
  std::wstring query(512, L'\0');
  const int length = GetWindowTextW(state.search, query.data(),
                                    static_cast<int>(query.size()));
  query.resize(length > 0 ? static_cast<size_t>(length) : 0);
  query = Lowercase(query);
  SendMessageW(state.list, LB_RESETCONTENT, 0, 0);
  state.filtered.clear();
  for (const auto& app : state.owner->running_apps_) {
    const bool match =
        query.empty() ||
        Lowercase(app.app_id).find(query) != std::wstring::npos ||
        Lowercase(app.display_name).find(query) != std::wstring::npos;
    if (match) {
      state.filtered.push_back(app);
      SendMessageW(state.list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(app.display_name.c_str()));
    }
  }
  if (!state.filtered.empty()) {
    SendMessageW(state.list, LB_SETCURSEL, 0, 0);
  }
  EnableWindow(state.chinese, !state.filtered.empty());
  EnableWindow(state.english, !state.filtered.empty());
}

LRESULT CALLBACK AppPickerProc(HWND hwnd, UINT message, WPARAM wparam,
                               LPARAM lparam) {
  auto* state = reinterpret_cast<AppPickerState*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_NCCREATE) {
    auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
    state = reinterpret_cast<AppPickerState*>(create->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    state->hwnd = hwnd;
  }
  if (!state || !state->owner) {
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  SettingsWindowImpl* owner = state->owner;
  switch (message) {
    case WM_CREATE: {
      HINSTANCE instance = reinterpret_cast<CREATESTRUCTW*>(lparam)->hInstance;
      const int w = owner->S(540);
      // Header hint
      HWND hint = CreateWindowExW(
          0, L"STATIC", L"选择正在运行的应用：", WS_CHILD | WS_VISIBLE,
          owner->S(18), owner->S(14), w - owner->S(36), owner->S(22), hwnd,
          nullptr, instance, nullptr);
      SendMessageW(hint, WM_SETFONT,
                   reinterpret_cast<WPARAM>(owner->body_font_), TRUE);
      state->search = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"EDIT", L"",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
          owner->S(18), owner->S(42), w - owner->S(36), owner->S(28), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(4101)), instance,
          nullptr);
      SendMessageW(state->search, WM_SETFONT,
                   reinterpret_cast<WPARAM>(owner->body_font_), TRUE);
      SendMessageW(state->search, EM_SETCUEBANNER, TRUE,
                   reinterpret_cast<LPARAM>(L"搜索应用名称或可执行文件"));
      state->list = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"LISTBOX", L"",
          WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
              LBS_NOINTEGRALHEIGHT,
          owner->S(18), owner->S(80), w - owner->S(36), owner->S(300), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(4102)), instance,
          nullptr);
      SendMessageW(state->list, WM_SETFONT,
                   reinterpret_cast<WPARAM>(owner->body_font_), TRUE);
      const int by = owner->S(396);
      state->chinese = CreateWindowExW(
          0, L"BUTTON", L"设为中文",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
          owner->S(18), by, owner->S(120), owner->S(34), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(4103)), instance,
          nullptr);
      state->english = CreateWindowExW(
          0, L"BUTTON", L"设为英文",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
          owner->S(146), by, owner->S(120), owner->S(34), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(4104)), instance,
          nullptr);
      state->cancel = CreateWindowExW(
          0, L"BUTTON", L"取消",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
          w - owner->S(118), by, owner->S(100), owner->S(34), hwnd,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDCANCEL)), instance,
          nullptr);
      for (HWND control : {state->chinese, state->english, state->cancel}) {
        SendMessageW(control, WM_SETFONT,
                     reinterpret_cast<WPARAM>(owner->body_font_), TRUE);
      }
      PickerPopulate(*state);
      SetFocus(state->search);
      return 0;
    }
    case WM_COMMAND: {
      const WORD id = LOWORD(wparam);
      const WORD code = HIWORD(wparam);
      if (id == 4101 && code == EN_CHANGE) {
        PickerPopulate(*state);
        return 0;
      }
      if (id == 4102 && code == LBN_DBLCLK) {
        const int selected = static_cast<int>(
            SendMessageW(state->list, LB_GETCURSEL, 0, 0));
        if (selected >= 0 &&
            selected < static_cast<int>(state->filtered.size())) {
          state->chosen_app = state->filtered[selected].app_id;
          state->chosen_mode = 1;
          state->accepted = true;
          DestroyWindow(hwnd);
        }
        return 0;
      }
      if (id == 4103 || id == 4104) {
        const int selected = static_cast<int>(
            SendMessageW(state->list, LB_GETCURSEL, 0, 0));
        if (selected >= 0 &&
            selected < static_cast<int>(state->filtered.size())) {
          state->chosen_app = state->filtered[selected].app_id;
          state->chosen_mode = id == 4103 ? 1 : 2;
          state->accepted = true;
          DestroyWindow(hwnd);
        }
        return 0;
      }
      if (id == IDCANCEL) {
        DestroyWindow(hwnd);
        return 0;
      }
      break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX: {
      HDC hdc = reinterpret_cast<HDC>(wparam);
      SetTextColor(hdc, owner->Colors().text);
      SetBkColor(hdc, owner->Colors().window);
      return reinterpret_cast<LRESULT>(
          GetStockObject(WHITE_BRUSH));
    }
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

bool SettingsWindowImpl::EnsureRules(bool reload) {
  if (!rules_initialized_ || reload) {
    rules_ = AppRulesStore::Load();
    rules_initialized_ = true;
  }
  return true;
}

void SettingsWindowImpl::SaveRules() {
  PersistRules(this, "规则已保存并立即生效");
}

void SettingsWindowImpl::LoadRunningApplications() {
  EnumAppsContext context;
  EnumWindows(&EnumRunningAppsProc, reinterpret_cast<LPARAM>(&context));
  running_apps_.clear();
  running_apps_.reserve(context.apps.size());
  for (const auto& item : context.apps) {
    RunningApplication app;
    app.app_id = item.first;
    app.display_name = item.second;
    running_apps_.push_back(std::move(app));
  }
  std::sort(running_apps_.begin(), running_apps_.end(),
            [](const RunningApplication& left, const RunningApplication& right) {
              return _wcsicmp(left.display_name.c_str(),
                              right.display_name.c_str()) < 0;
            });
}

void SettingsWindowImpl::OpenRunningAppPicker() {
  if (running_apps_.empty()) {
    LoadRunningApplications();
  }
  if (running_apps_.empty()) {
    rules_status_ = "未发现正在运行的应用窗口";
    rules_status_error_ = true;
    Relayout();
    return;
  }
  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW cls = {};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = AppPickerProc;
    cls.hInstance = instance_;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    cls.lpszClassName = L"RimeFlowRunningAppPicker";
    RegisterClassExW(&cls);
    registered = true;
  }
  RECT rect = {0, 0, S(540), S(452)};
  AdjustWindowRectEx(&rect, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE,
                     WS_EX_DLGMODALFRAME);
  AppPickerState state;
  state.owner = this;
  state.hwnd = CreateWindowExW(
      WS_EX_DLGMODALFRAME, L"RimeFlowRunningAppPicker", L"添加应用输入规则",
      WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, rect.right - rect.left,
      rect.bottom - rect.top, hwnd_, nullptr, instance_, &state);
  if (!state.hwnd) {
    return;
  }
  CentreOnOwner(state.hwnd, hwnd_);
  RunPickerModal(state.hwnd, hwnd_);
  if (!state.accepted) {
    return;
  }
  const AppInputMode mode = state.chosen_mode == 2 ? AppInputMode::English
                                                   : AppInputMode::Chinese;
  rules_.SetRule(state.chosen_app, mode);
  std::string message = "已为“";
  message += ui::Narrow(state.chosen_app);
  message += "”设置：";
  message += state.chosen_mode == 2 ? "英文" : "中文";
  PersistRules(this, message);
}

void SettingsWindowImpl::SetRuleMode(const std::string& app_id,
                                     int mode_index) {
  const std::wstring app = ui::Widen(app_id);
  if (mode_index == 0) {
    rules_.ClearRule(app);
    PersistRules(this, "已改为跟随全局默认设置");
  } else if (mode_index == 1) {
    rules_.SetRule(app, AppInputMode::Chinese);
    PersistRules(this, "输入规则已设为：中文");
  } else if (mode_index == 2) {
    rules_.SetRule(app, AppInputMode::English);
    PersistRules(this, "输入规则已设为：英文");
  }
}

void SettingsWindowImpl::ClearRuleOverride(const std::string& app_id) {
  rules_.ClearOverride(ui::Widen(app_id));
  PersistRules(this, "已清除该应用的手动选择记录");
}

void SettingsWindowImpl::RemoveRule(const std::string& app_id) {
  const std::wstring app_id_w = ui::Widen(app_id);
  const std::wstring message =
      L"移除“" + app_id_w + L"”的输入规则？\r\n将同时删除该应用的规则与手动选择记录。";
  if (MessageBoxW(hwnd_, message.c_str(), L"移除输入规则",
                  MB_OKCANCEL | MB_ICONWARNING) != IDOK) {
    return;
  }
  rules_.ClearRule(app_id_w);
  PersistRules(this, "已移除该应用的规则和手动记录");
}

void SettingsWindowImpl::BuildRulesPage(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const int logical_client_width = x + width + 32;
  const bool english = English();

  AddButton("rules:add", Tr(L"Add application", L"添加应用"),
            {logical_client_width - 138, 22, logical_client_width - 32, 52},
            WidgetStyle::Primary, Tr(L"+ Add app", L"＋ 添加应用"), {}, false,
            false, {}, true);

  // Master switch and default mode card.
  const int master_h = 112;
  Round({x, y, x + width, y + master_h}, 12, colors.card, colors.hairline, 1);
  AddToggle("rules:toggle", Tr(L"Switch Chinese/English per app",
                               L"按应用切换中英文"),
            Tr(L"Manual switches also remember each app's last mode.",
               L"手动切换后，记住该应用最后使用的模式。"),
            {x + 4, y + 4, x + width - 4, y + 56}, rules_.enabled);
  Line(x + 16, x + width - 16, y + 58, colors.hairline);
  Label(Tr(L"Default mode for other apps", L"其他应用的默认模式"),
        {x + 16, y + 64, x + width - 300, y + 104}, 13, colors.text);
  const std::wstring modes[3] = {Tr(L"Follow current", L"跟随当前"),
                                 Tr(L"Chinese", L"中文"),
                                 Tr(L"English", L"英文")};
  const int seg_w = 86;
  int mx = x + width - 16 - seg_w * 3;
  for (int i = 0; i < 3; ++i) {
    AddSegment("rules:default", i, modes[i],
               {mx + i * seg_w, y + 68, mx + (i + 1) * seg_w, y + 100},
               static_cast<int>(rules_.default_mode) == i, i == 0, i == 2,
               !rules_.enabled);
  }
  y += master_h + 18;

  // List header with search.
  Label(Tr(L"Application rules", L"应用规则"), {x, y, x + 200, y + 30}, 13,
        colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  AddEdit("rules.search", Tr(L"Search apps", L"搜索应用"), rules_search_,
          {x + width - 268, y, x + width, y + 32}, {}, false, false, false);
  y += 44;

  const std::vector<AppRuleEntry> entries = rules_.Entries();
  std::vector<AppRuleEntry> filtered;
  const std::wstring query = Lowercase(rules_search_);
  for (const auto& entry : entries) {
    if (MatchesSearch(entry, query, english)) {
      filtered.push_back(entry);
    }
  }

  if (filtered.empty()) {
    const int empty_h = 156;
    Round({x, y, x + width, y + empty_h}, 12, colors.card, colors.hairline, 1);
    Label(entries.empty() ? Tr(L"No application rules yet",
                               L"尚未配置应用规则")
                          : Tr(L"No matching applications",
                               L"没有匹配的应用"),
          {x + 20, y + 46, x + width - 20, y + 76}, 14, colors.text,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    Label(entries.empty()
              ? Tr(L"Use “Add application” to create a rule.",
                   L"点击“添加应用”选择正在运行的应用，创建第一条规则。")
              : Tr(L"Try a different application name or mode.",
                   L"请尝试其他应用名称或输入模式。"),
          {x + 20, y + 80, x + width - 20, y + 108}, 12, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    y += empty_h + 12;
    return;
  }

  const int row_h = 62;
  const int list_h = row_h * static_cast<int>(filtered.size());
  Round({x, y, x + width, y + list_h + 4}, 12, colors.card, colors.hairline, 1);
  for (size_t index = 0; index < filtered.size(); ++index) {
    const AppRuleEntry& entry = filtered[index];
    const int row_y = y + 2 + static_cast<int>(index) * row_h;
    const std::wstring app_id = entry.app_id;
    const std::string app_id_narrow = ui::Narrow(app_id);

    const int remove_w = 56;
    const int seg_w = 62;
    const int seg_x = x + width - 16 - remove_w - 8 - seg_w * 3;
    const int clear_x = seg_x - 78;
    Label(app_id, {x + 20, row_y + 8, std::max(x + 160, seg_x - 160),
                   row_y + 28},
          13, colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    std::wstring sub = RuleModeText(entry.has_rule, entry.rule_mode, english);
    if (entry.has_override) {
      sub += L" · ";
      sub += Tr(L"manual: ", L"手动：");
      sub += RuleModeText(true, entry.override_mode, english);
    } else {
      sub += Tr(L" · follows global default", L" · 跟随全局默认");
    }
    Label(sub, {x + 20, row_y + 30, std::max(x + 160, seg_x - 160),
                row_y + 50},
          11, colors.secondary, DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                    DT_END_ELLIPSIS);

    const int selected = !entry.has_rule
                             ? 0
                             : (entry.rule_mode == AppInputMode::English ? 2
                                                                         : 1);
    const std::wstring options[3] = {Tr(L"Default", L"默认"),
                                     Tr(L"Chinese", L"中文"),
                                     Tr(L"English", L"英文")};
    for (int mode = 0; mode < 3; ++mode) {
      AddSegment("rules:mode:" + app_id_narrow, mode, options[mode],
                 {seg_x + mode * seg_w, row_y + 15,
                  seg_x + (mode + 1) * seg_w, row_y + 45},
                 selected == mode, mode == 0, mode == 2, !rules_.enabled);
    }
    if (entry.has_override) {
      AddButton("rules:clear:" + app_id_narrow, Tr(L"Clear manual choice",
                                                   L"清除手动记录"),
                {clear_x, row_y + 15, clear_x + 68, row_y + 45},
                WidgetStyle::Link, Tr(L"Clear", L"清除"));
    }
    AddButton("rules:remove:" + app_id_narrow,
              Tr(L"Remove rule", L"移除规则"),
              {x + width - 16 - remove_w, row_y + 15, x + width - 16,
               row_y + 45},
              WidgetStyle::Link, Tr(L"Remove", L"移除"));
    if (index + 1 < filtered.size()) {
      Line(x + 16, x + width - 16, row_y + row_h - 1, colors.hairline);
    }
  }
  y += list_h + 10;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
