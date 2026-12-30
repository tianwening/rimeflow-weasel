#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "AppRulesDialog.h"

#include <WeaselUtility.h>
#include <commctrl.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr int kEnableCheckbox = 1101;
constexpr int kDefaultCombo = 1102;
constexpr int kAppCombo = 1103;
constexpr int kModeCombo = 1104;
constexpr int kAddButton = 1105;
constexpr int kListView = 1106;
constexpr int kClearButton = 1107;
constexpr int kDeleteButton = 1108;
constexpr int kStatusLabel = 1109;

const wchar_t* Text(bool english, const wchar_t* en, const wchar_t* zh) {
  return english ? en : zh;
}

std::wstring Lowercase(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) {
    return static_cast<wchar_t>(std::towlower(c));
  });
  return value;
}

std::wstring ExeNameFromPath(const std::wstring& path) {
  const size_t separator = path.find_last_of(L"\\/");
  return separator == std::wstring::npos ? path : path.substr(separator + 1);
}

struct EnumWindowsContext {
  std::map<std::wstring, std::wstring> apps;
};

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM l_param) {
  auto* context = reinterpret_cast<EnumWindowsContext*>(l_param);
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

struct RulesDialogTemplate {
  DLGTEMPLATE dialog;
  WORD data[512];
};

}  // namespace

INT_PTR AppRulesDialog::DoModal(HWND parent) {
  english_ = PRIMARYLANGID(get_language_id()) == LANG_ENGLISH;

  RulesDialogTemplate dialog_template = {};
  dialog_template.dialog.style = DS_MODALFRAME | DS_FIXEDSYS | DS_SETFONT |
                                 WS_POPUP | WS_CAPTION | WS_SYSMENU;
  dialog_template.dialog.cdit = 0;
  dialog_template.dialog.x = 0;
  dialog_template.dialog.y = 0;
  dialog_template.dialog.cx = 460;
  dialog_template.dialog.cy = 326;

  size_t offset = 0;
  dialog_template.data[offset++] = 0;  // no menu
  dialog_template.data[offset++] = 0;  // default dialog class
  const wchar_t* title = Text(english_, L"RimeFlow Application Input Rules",
                              L"RimeFlow 应用输入规则");
  for (; *title; ++title) {
    dialog_template.data[offset++] = static_cast<WORD>(*title);
  }
  dialog_template.data[offset++] = 0;
  dialog_template.data[offset++] = 9;  // point size
  const wchar_t* typeface = L"MS Shell Dlg";
  for (; *typeface; ++typeface) {
    dialog_template.data[offset++] = static_cast<WORD>(*typeface);
  }
  dialog_template.data[offset++] = 0;

  return DialogBoxIndirectParamW(
      GetModuleHandleW(nullptr),
      reinterpret_cast<LPCDLGTEMPLATEW>(&dialog_template.dialog), parent,
      &AppRulesDialog::DialogProc, reinterpret_cast<LPARAM>(this));
}

INT_PTR CALLBACK AppRulesDialog::DialogProc(HWND hwnd,
                                            UINT message,
                                            WPARAM w_param,
                                            LPARAM l_param) {
  if (message == WM_INITDIALOG) {
    auto* self = reinterpret_cast<AppRulesDialog*>(l_param);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    if (!self) {
      return FALSE;
    }
    self->hwnd_ = hwnd;
    return self->OnInit();
  }

  auto* self =
      reinterpret_cast<AppRulesDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (message == WM_COMMAND && self) {
    self->OnCommand(LOWORD(w_param), HIWORD(w_param));
    return TRUE;
  }
  if (message == WM_CLOSE) {
    EndDialog(hwnd, IDCANCEL);
    return TRUE;
  }
  return FALSE;
}

HWND AppRulesDialog::CreateControl(LPCWSTR class_name,
                                   LPCWSTR text,
                                   DWORD style,
                                   DWORD extended_style,
                                   int x,
                                   int y,
                                   int width,
                                   int height,
                                   int id) {
  RECT rect = {x, y, x + width, y + height};
  MapDialogRect(hwnd_, &rect);
  HWND control = CreateWindowExW(
      extended_style, class_name, text, WS_CHILD | WS_VISIBLE | style,
      rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
      hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  if (control) {
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(hwnd_, WM_GETFONT, 0, 0));
    if (font) {
      SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
  }
  return control;
}

INT_PTR AppRulesDialog::OnInit() {
  store_ = rimeflow::AppRulesStore::Load();

  enabled_checkbox_ = CreateControl(
      L"BUTTON",
      Text(english_, L"Enable per-app input rules", L"启用按应用输入规则"),
      BS_AUTOCHECKBOX | WS_TABSTOP, 0, 10, 10, 420, 14, kEnableCheckbox);
  CreateControl(L"STATIC",
                Text(english_, L"Unconfigured apps:", L"未配置应用时："),
                SS_LEFT, 0, 10, 34, 140, 12, 0);
  default_combo_ = CreateControl(L"COMBOBOX", L"",
                                 CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0,
                                 155, 31, 170, 90, kDefaultCombo);
  CreateControl(
      L"STATIC",
      Text(english_, L"Choose a running application and its input mode:",
           L"选择正在运行的应用及其输入模式："),
      SS_LEFT, 0, 10, 56, 440, 12, 0);
  app_combo_ = CreateControl(L"COMBOBOX", L"",
                             CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, 10,
                             72, 300, 160, kAppCombo);
  mode_combo_ = CreateControl(L"COMBOBOX", L"",
                              CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0,
                              315, 72, 90, 90, kModeCombo);
  add_button_ =
      CreateControl(L"BUTTON", Text(english_, L"Add / Update", L"添加/更新"),
                    BS_PUSHBUTTON | WS_TABSTOP, 0, 410, 71, 40, 16, kAddButton);
  list_view_ = CreateControl(
      WC_LISTVIEWW, L"",
      LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP,
      WS_EX_CLIENTEDGE, 10, 94, 440, 170, kListView);
  clear_button_ = CreateControl(
      L"BUTTON", Text(english_, L"Clear manual", L"清除手动"),
      BS_PUSHBUTTON | WS_TABSTOP, 0, 10, 270, 90, 16, kClearButton);
  delete_button_ = CreateControl(L"BUTTON", Text(english_, L"Delete", L"删除"),
                                 BS_PUSHBUTTON | WS_TABSTOP, 0, 105, 270, 70,
                                 16, kDeleteButton);
  status_label_ = CreateControl(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0, 180,
                                271, 270, 14, kStatusLabel);
  CreateControl(L"BUTTON", Text(english_, L"OK", L"确定"),
                BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 330, 296, 55, 16, IDOK);
  CreateControl(L"BUTTON", Text(english_, L"Cancel", L"取消"),
                BS_PUSHBUTTON | WS_TABSTOP, 0, 392, 296, 58, 16, IDCANCEL);

  SendMessageW(enabled_checkbox_, BM_SETCHECK,
               store_.enabled ? BST_CHECKED : BST_UNCHECKED, 0);

  SendMessageW(
      default_combo_, CB_ADDSTRING, 0,
      reinterpret_cast<LPARAM>(Text(english_, L"Follow current", L"跟随当前")));
  SendMessageW(default_combo_, CB_ADDSTRING, 0,
               reinterpret_cast<LPARAM>(Text(english_, L"Chinese", L"中文")));
  SendMessageW(default_combo_, CB_ADDSTRING, 0,
               reinterpret_cast<LPARAM>(Text(english_, L"English", L"英文")));
  SendMessageW(default_combo_, CB_SETCURSEL,
               static_cast<WPARAM>(store_.default_mode), 0);

  SendMessageW(mode_combo_, CB_ADDSTRING, 0,
               reinterpret_cast<LPARAM>(Text(english_, L"Chinese", L"中文")));
  SendMessageW(mode_combo_, CB_ADDSTRING, 0,
               reinterpret_cast<LPARAM>(Text(english_, L"English", L"英文")));
  SendMessageW(mode_combo_, CB_SETCURSEL, 0, 0);

  PopulateApplications();

  RECT list_rect = {};
  GetClientRect(list_view_, &list_rect);
  const int list_width = (std::max)<int>(list_rect.right - list_rect.left, 200);
  ListView_SetExtendedListViewStyle(list_view_,
                                    LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
  LVCOLUMNW column = {};
  column.mask = LVCF_TEXT | LVCF_WIDTH;
  column.cx = list_width * 40 / 100;
  column.pszText = const_cast<LPWSTR>(Text(english_, L"Application", L"应用"));
  ListView_InsertColumn(list_view_, 0, &column);
  column.cx = list_width * 30 / 100;
  column.pszText = const_cast<LPWSTR>(Text(english_, L"Rule", L"规则"));
  ListView_InsertColumn(list_view_, 1, &column);
  column.cx = list_width * 30 / 100;
  column.pszText =
      const_cast<LPWSTR>(Text(english_, L"Manual mode", L"手动选择"));
  ListView_InsertColumn(list_view_, 2, &column);

  RefreshList();
  SetFocus(enabled_checkbox_);
  return TRUE;
}

void AppRulesDialog::PopulateApplications() {
  candidates_.clear();
  EnumWindowsContext context;
  EnumWindows(&EnumWindowsProc, reinterpret_cast<LPARAM>(&context));
  for (const auto& item : context.apps) {
    candidates_.push_back({item.first, item.second});
  }

  SendMessageW(app_combo_, CB_RESETCONTENT, 0, 0);
  if (candidates_.empty()) {
    SendMessageW(app_combo_, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(
                     Text(english_, L"(No running windowed application found)",
                          L"（未发现正在运行的应用窗口）")));
    SendMessageW(app_combo_, CB_SETCURSEL, 0, 0);
    EnableWindow(add_button_, FALSE);
    return;
  }

  for (const auto& candidate : candidates_) {
    SendMessageW(app_combo_, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(candidate.label.c_str()));
  }
  SendMessageW(app_combo_, CB_SETCURSEL, 0, 0);
  EnableWindow(add_button_, TRUE);
}

void AppRulesDialog::RefreshList() {
  ListView_DeleteAllItems(list_view_);
  entries_ = store_.Entries();

  const auto mode_text = [this](rimeflow::AppInputMode mode) {
    if (mode == rimeflow::AppInputMode::English) {
      return english_ ? L"English" : L"英文";
    }
    return english_ ? L"Chinese" : L"中文";
  };

  for (size_t index = 0; index < entries_.size(); ++index) {
    const auto& entry = entries_[index];
    LVITEMW item = {};
    item.mask = LVIF_TEXT | LVIF_PARAM;
    item.iItem = static_cast<int>(index);
    item.pszText = const_cast<LPWSTR>(entry.app_id.c_str());
    item.lParam = static_cast<LPARAM>(index);
    const int row = ListView_InsertItem(list_view_, &item);

    std::wstring rule_text = entry.has_rule
                                 ? mode_text(entry.rule_mode)
                                 : (english_ ? L"Follow default" : L"跟随默认");
    ListView_SetItemText(list_view_, row, 1, rule_text.data());

    std::wstring override_text =
        entry.has_override ? mode_text(entry.override_mode) : L"-";
    ListView_SetItemText(list_view_, row, 2, override_text.data());
  }
}

int AppRulesDialog::SelectedListIndex() const {
  return ListView_GetNextItem(list_view_, -1, LVNI_SELECTED);
}

void AppRulesDialog::SetStatus(const wchar_t* text) {
  SetWindowTextW(status_label_, text);
}

void AppRulesDialog::OnAddOrUpdate() {
  const int app_index =
      static_cast<int>(SendMessageW(app_combo_, CB_GETCURSEL, 0, 0));
  if (app_index < 0 || app_index >= static_cast<int>(candidates_.size())) {
    SetStatus(
        Text(english_, L"Select an application first.", L"请先选择应用。"));
    return;
  }
  const int mode_index =
      static_cast<int>(SendMessageW(mode_combo_, CB_GETCURSEL, 0, 0));
  const auto mode = mode_index == 1 ? rimeflow::AppInputMode::English
                                    : rimeflow::AppInputMode::Chinese;
  store_.SetRule(candidates_[app_index].app_id, mode);
  RefreshList();
  SetStatus(Text(english_, L"Updated. Click OK to save.",
                 L"已更新，点击确定后保存。"));
}

void AppRulesDialog::OnClearOverride() {
  const int selected = SelectedListIndex();
  if (selected < 0 || selected >= static_cast<int>(entries_.size())) {
    SetStatus(Text(english_, L"Select a rule first.", L"请先选择一条规则。"));
    return;
  }
  store_.ClearOverride(entries_[selected].app_id);
  RefreshList();
  SetStatus(Text(english_, L"Manual choice cleared. Click OK to save.",
                 L"已清除手动选择，点击确定后保存。"));
}

void AppRulesDialog::OnDelete() {
  const int selected = SelectedListIndex();
  if (selected < 0 || selected >= static_cast<int>(entries_.size())) {
    SetStatus(Text(english_, L"Select a rule first.", L"请先选择一条规则。"));
    return;
  }
  store_.ClearRule(entries_[selected].app_id);
  RefreshList();
  SetStatus(Text(english_, L"Deleted. Click OK to save.",
                 L"已删除，点击确定后保存。"));
}

void AppRulesDialog::OnAccept() {
  store_.enabled =
      SendMessageW(enabled_checkbox_, BM_GETCHECK, 0, 0) == BST_CHECKED;
  const int default_mode =
      static_cast<int>(SendMessageW(default_combo_, CB_GETCURSEL, 0, 0));
  if (default_mode >= 0 && default_mode <= 2) {
    store_.default_mode = static_cast<rimeflow::AppDefaultMode>(default_mode);
  }
  if (!store_.Save()) {
    MessageBoxW(hwnd_,
                Text(english_, L"Failed to save application input rules.",
                     L"保存应用输入规则失败。"),
                Text(english_, L"RimeFlow", L"RimeFlow"), MB_OK | MB_ICONERROR);
    return;
  }
  EndDialog(hwnd_, IDOK);
}

void AppRulesDialog::OnCommand(UINT id, UINT code) {
  if (id == IDOK && code == BN_CLICKED) {
    OnAccept();
  } else if (id == IDCANCEL && code == BN_CLICKED) {
    EndDialog(hwnd_, IDCANCEL);
  } else if (id == kAddButton && code == BN_CLICKED) {
    OnAddOrUpdate();
  } else if (id == kClearButton && code == BN_CLICKED) {
    OnClearOverride();
  } else if (id == kDeleteButton && code == BN_CLICKED) {
    OnDelete();
  }
}

#endif  // RIMEFLOW_BUILD
