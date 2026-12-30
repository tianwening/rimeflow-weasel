#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSyncDialogs.h"
#include "RimeFlowSyncService.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using rimeflow::sync::ClipboardHistoryEntry;
using rimeflow::sync::InviteInfo;
using rimeflow::sync::JoinPollResult;
using rimeflow::sync::JoinSessionInfo;
using rimeflow::sync::PairingRequestInfo;
using rimeflow::sync::PeerInfo;
using rimeflow::sync::SyncService;

namespace {

constexpr UINT kAsyncDoneMessage = WM_APP + 0x71;
constexpr UINT_PTR kPollTimerId = 1;
constexpr UINT kPollIntervalMs = 2000;

struct DialogTemplateBuffer {
  DLGTEMPLATE dialog;
  WORD data[512];
};

bool IsEnglishUi() {
  return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_ENGLISH;
}

const wchar_t* Text(bool english, const wchar_t* en, const wchar_t* zh) {
  return english ? en : zh;
}

std::wstring ToWide(const std::string& value) {
  return rimeflow::sync::Utf8ToWide(value);
}

std::string ToUtf8(const std::wstring& value) {
  return rimeflow::sync::WideToUtf8(value);
}

std::wstring WindowText(HWND hwnd) {
  if (!hwnd) {
    return L"";
  }
  const int length = GetWindowTextLengthW(hwnd);
  if (length <= 0) {
    return L"";
  }
  std::wstring value(static_cast<size_t>(length) + 1, L'\0');
  const int copied = GetWindowTextW(hwnd, value.data(), length + 1);
  value.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
  return value;
}

std::string WindowTextUtf8(HWND hwnd) {
  return ToUtf8(WindowText(hwnd));
}

void SetText(HWND hwnd, const wchar_t* text) {
  if (hwnd) {
    SetWindowTextW(hwnd, text ? text : L"");
  }
}

void SetText(HWND hwnd, const std::wstring& text) {
  if (hwnd) {
    SetWindowTextW(hwnd, text.c_str());
  }
}

void SetText(HWND hwnd, const std::string& value) {
  SetText(hwnd, ToWide(value));
}

HWND CreateControl(HWND dialog,
                   LPCWSTR class_name,
                   LPCWSTR text,
                   DWORD style,
                   DWORD extended_style,
                   int x,
                   int y,
                   int width,
                   int height,
                   int id) {
  RECT rect = {x, y, x + width, y + height};
  MapDialogRect(dialog, &rect);
  HWND control = CreateWindowExW(
      extended_style, class_name, text, WS_CHILD | WS_VISIBLE | style,
      rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
      dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
      GetModuleHandleW(nullptr), nullptr);
  if (control) {
    HFONT font =
        reinterpret_cast<HFONT>(SendMessageW(dialog, WM_GETFONT, 0, 0));
    if (font) {
      SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
  }
  return control;
}

INT_PTR ShowTemplateDialog(HWND parent,
                           const wchar_t* title,
                           int width,
                           int height,
                           DLGPROC proc,
                           LPARAM lparam) {
  DialogTemplateBuffer buffer = {};
  buffer.dialog.style = DS_MODALFRAME | DS_FIXEDSYS | DS_SETFONT | DS_CENTER |
                        WS_POPUP | WS_CAPTION | WS_SYSMENU;
  buffer.dialog.cx = static_cast<short>(width);
  buffer.dialog.cy = static_cast<short>(height);

  size_t offset = 0;
  buffer.data[offset++] = 0;  // no menu
  buffer.data[offset++] = 0;  // default dialog class
  for (const wchar_t* cursor = title; cursor && *cursor; ++cursor) {
    buffer.data[offset++] = static_cast<WORD>(*cursor);
  }
  buffer.data[offset++] = 0;
  buffer.data[offset++] = 9;  // point size
  const wchar_t* typeface = L"MS Shell Dlg";
  for (const wchar_t* cursor = typeface; *cursor; ++cursor) {
    buffer.data[offset++] = static_cast<WORD>(*cursor);
  }
  buffer.data[offset++] = 0;

  return DialogBoxIndirectParamW(
      GetModuleHandleW(nullptr),
      reinterpret_cast<LPCDLGTEMPLATEW>(&buffer.dialog), parent, proc, lparam);
}

int ListSelection(HWND list) {
  return static_cast<int>(SendMessageW(list, LB_GETCURSEL, 0, 0));
}

void SetListItems(HWND list, const std::vector<std::wstring>& items) {
  SendMessageW(list, LB_RESETCONTENT, 0, 0);
  for (const auto& item : items) {
    SendMessageW(list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(item.c_str()));
  }
  if (!items.empty()) {
    SendMessageW(list, LB_SETCURSEL, 0, 0);
  }
}

std::wstring Shorten(std::wstring value, size_t limit) {
  for (auto& ch : value) {
    if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
      ch = L' ';
    }
  }
  if (value.size() > limit) {
    value.resize(limit);
    value.append(L"…");
  }
  return value;
}

std::wstring ShortDeviceId(const std::string& device_id) {
  std::wstring wide = ToWide(device_id);
  if (wide.size() > 12) {
    wide = wide.substr(0, 12) + L"…";
  }
  return wide;
}

std::wstring DisplayNameOrId(const std::string& name,
                             const std::string& device_id) {
  return ToWide(name.empty() ? device_id : name);
}

std::wstring DescribeError(const std::string& code, bool english) {
  if (code.empty()) {
    return Text(english, L"Unknown error", L"未知错误");
  }
  if (code == "core_not_loaded") {
    return Text(english, L"Sync core is unavailable.",
                L"同步核心不可用。");
  }
  if (code == "not_configured") {
    return Text(english, L"Not paired yet.", L"尚未完成配对。");
  }
  if (code == "no_active_peers") {
    return Text(english, L"No active peer devices yet.",
                L"当前没有可用的对端设备。");
  }
  if (code == "auth_revoked") {
    return Text(english, L"Device authorization was revoked.",
                L"设备授权已失效，请重新配对。");
  }
  if (code == "invalid_pair_uri") {
    return Text(english, L"The pairing link is invalid.",
                L"配对链接格式无效。");
  }
  if (code == "owner_only") {
    return Text(english, L"Only the group owner can create invitations.",
                L"只有设备组所有者可以创建配对邀请。");
  }
  if (code == "cannot_revoke_self") {
    return Text(english, L"This device cannot revoke itself.",
                L"不能撤销当前设备。");
  }
  if (code == "device_not_found") {
    return Text(english, L"The device no longer exists.",
                L"设备已不存在。");
  }
  return ToWide(code);
}

class AsyncRunner {
 public:
  AsyncRunner() = default;
  ~AsyncRunner() { Join(); }

  AsyncRunner(const AsyncRunner&) = delete;
  AsyncRunner& operator=(const AsyncRunner&) = delete;

  void SetHwnd(HWND hwnd) { hwnd_ = hwnd; }

  bool IsBusy() const { return busy_.load(); }

  void Start(std::function<void()> work, std::function<void()> done) {
    if (busy_.exchange(true)) {
      return;
    }
    Join();
    worker_ = std::thread(
        [this, work = std::move(work), done = std::move(done)]() mutable {
          try {
            if (work) {
              work();
            }
          } catch (...) {
          }
          {
            std::lock_guard<std::mutex> lock(mutex_);
            completed_.push_back(std::move(done));
          }
          if (hwnd_) {
            PostMessageW(hwnd_, kAsyncDoneMessage, 0, 0);
          }
        });
  }

  bool Complete() {
    if (!busy_.load()) {
      return false;
    }
    Join();
    std::function<void()> done;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!completed_.empty()) {
        done = std::move(completed_.front());
        completed_.pop_front();
      }
    }
    busy_.store(false);
    if (done) {
      done();
    }
    return true;
  }

 private:
  void Join() {
    if (worker_.joinable()) {
      worker_.join();
    }
  }

  HWND hwnd_ = nullptr;
  std::atomic<bool> busy_{false};
  std::thread worker_;
  std::mutex mutex_;
  std::deque<std::function<void()>> completed_;
};

class InviteDialog {
 public:
  explicit InviteDialog(SyncService& service) : service_(service) {}

  INT_PTR DoModal(HWND parent) {
    english_ = IsEnglishUi();
    return ShowTemplateDialog(
        parent, Text(english_, L"RimeFlow Pairing", L"RimeFlow 配对"),
        560, 388, &InviteDialog::DialogProc,
        reinterpret_cast<LPARAM>(this));
  }

 private:
  static INT_PTR CALLBACK DialogProc(HWND hwnd,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam) {
    if (message == WM_INITDIALOG) {
      auto* self = reinterpret_cast<InviteDialog*>(lparam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(self));
      if (!self) {
        return FALSE;
      }
      self->hwnd_ = hwnd;
      self->runner_.SetHwnd(hwnd);
      return self->OnInit();
    }
    auto* self = reinterpret_cast<InviteDialog*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
      return FALSE;
    }
    if (message == kAsyncDoneMessage) {
      self->runner_.Complete();
      return TRUE;
    }
    if (message == WM_TIMER && wparam == kPollTimerId) {
      self->OnTimer();
      return TRUE;
    }
    if (message == WM_COMMAND) {
      self->OnCommand(LOWORD(wparam), HIWORD(wparam));
      return TRUE;
    }
    if (message == WM_CLOSE) {
      self->OnClose();
      return TRUE;
    }
    return FALSE;
  }

  INT_PTR OnInit() {
    CreateChildren();
    const auto status = service_.GetStatus();
    if (!status.server_url.empty()) {
      SetText(server_edit_, status.server_url);
    }
    SetText(name_edit_, SyncService::DefaultDisplayName());
    SetText(key_edit_, L"");
    UpdateControls();
    SetFocus(server_edit_);
    return TRUE;
  }

  void CreateChildren() {
    CreateControl(
        hwnd_, L"STATIC",
        Text(english_, L"Sync server URL (HTTPS recommended):",
             L"同步服务器地址（建议 HTTPS）："),
        SS_LEFT, 0, 10, 10, 530, 11, 0);
    server_edit_ = CreateControl(
        hwnd_, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        10, 23, 530, 14, kServerEdit);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Display name:", L"设备显示名称："),
                  SS_LEFT, 0, 10, 43, 300, 11, 0);
    name_edit_ = CreateControl(
        hwnd_, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        10, 56, 300, 14, kNameEdit);
    create_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Create invitation", L"创建配对邀请"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 320, 55, 140, 16, kCreateButton);
    status_label_ = CreateControl(hwnd_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX,
                                  0, 10, 78, 530, 28, kStatusLabel);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Invitation link for the new device:",
                       L"将以下链接发给新设备（请勿公开分享）："),
                  SS_LEFT, 0, 10, 108, 530, 11, 0);
    uri_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL |
            WS_VSCROLL,
        WS_EX_CLIENTEDGE, 10, 121, 430, 36, kUriEdit);
    copy_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Copy link", L"复制链接"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 448, 121, 92, 18, kCopyButton);

    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Pending join requests:",
                       L"等待批准的加入请求："),
                  SS_LEFT, 0, 10, 164, 350, 11, 0);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Ed25519 public key to verify:",
                       L"请核对的 Ed25519 公钥："),
                  SS_LEFT, 0, 370, 164, 160, 11, 0);
    requests_list_ = CreateControl(
        hwnd_, L"LISTBOX", L"",
        LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER |
            WS_TABSTOP,
        WS_EX_CLIENTEDGE, 10, 177, 350, 148, kRequestsList);
    key_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL |
            WS_VSCROLL,
        WS_EX_CLIENTEDGE, 370, 177, 160, 148, kKeyEdit);
    refresh_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Refresh requests", L"刷新请求"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 10, 333, 140, 16, kRefreshButton);
    approve_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Approve selected", L"批准所选设备"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 160, 333, 150, 16, kApproveButton);
    close_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Close", L"关闭"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 450, 357, 92, 18, IDCANCEL);
  }

  void OnCommand(UINT id, UINT code) {
    if (id == IDCANCEL && code == BN_CLICKED) {
      OnClose();
      return;
    }
    if (id == kCreateButton && code == BN_CLICKED) {
      OnCreateInvite();
      return;
    }
    if (id == kCopyButton && code == BN_CLICKED) {
      OnCopyLink();
      return;
    }
    if (id == kRefreshButton && code == BN_CLICKED) {
      StartRequestsRefresh();
      return;
    }
    if (id == kApproveButton && code == BN_CLICKED) {
      OnApprove();
      return;
    }
    if (id == kRequestsList && code == LBN_SELCHANGE) {
      UpdateSelectedRequest();
      UpdateControls();
    }
  }

  void OnClose() {
    if (runner_.IsBusy()) {
      SetStatus(Text(english_, L"Please wait for the current request to finish.",
                     L"请等待当前网络请求完成。"));
      return;
    }
    EndDialog(hwnd_, IDCANCEL);
  }

  void SetStatus(const std::wstring& text) { SetText(status_label_, text); }

  void UpdateControls() {
    const bool busy = runner_.IsBusy();
    const bool can_approve =
        !busy && invite_active_ && !invite_expired_ &&
        ListSelection(requests_list_) >= 0 &&
        ListSelection(requests_list_) < static_cast<int>(requests_.size());
    EnableWindow(server_edit_, !busy);
    EnableWindow(name_edit_, !busy);
    EnableWindow(create_button_, !busy);
    EnableWindow(copy_button_, !busy && !active_uri_.empty());
    EnableWindow(refresh_button_, !busy && invite_active_ && !invite_expired_);
    EnableWindow(requests_list_, invite_active_ && !invite_expired_);
    EnableWindow(key_edit_, invite_active_ && !invite_expired_);
    EnableWindow(approve_button_, can_approve);
    EnableWindow(close_button_, !busy);
  }

  void OnCreateInvite() {
    if (runner_.IsBusy()) {
      return;
    }
    const std::string server_url = WindowTextUtf8(server_edit_);
    if (server_url.empty()) {
      SetStatus(Text(english_, L"Enter the sync server URL first.",
                     L"请先输入同步服务器地址。"));
      return;
    }
    std::string display_name = WindowTextUtf8(name_edit_);
    if (display_name.empty()) {
      display_name = SyncService::DefaultDisplayName();
    }
    auto invite = std::make_shared<InviteInfo>();
    auto error = std::make_shared<std::string>();
    SetStatus(Text(english_, L"Creating a one-time invitation…",
                   L"正在创建一次性配对邀请…"));
    SyncService* service = &service_;
    runner_.Start(
        [service, server_url, display_name, invite, error] {
          if (!service->CreateInvite(server_url, display_name, *invite,
                                     *error)) {
            *error = error->empty() ? "create_invite_failed" : *error;
          }
        },
        [this, invite, error] {
          if (!error->empty()) {
            active_invite_ = InviteInfo{};
            active_uri_.clear();
            invite_active_ = false;
            invite_expired_ = false;
            KillTimer(hwnd_, kPollTimerId);
            SetText(uri_edit_, L"");
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          active_invite_ = *invite;
          active_uri_ = invite->pair_uri;
          invite_active_ = true;
          invite_expired_ = false;
          requests_.clear();
          SetListItems(requests_list_, std::vector<std::wstring>());
          SetText(key_edit_, L"");
          SetText(uri_edit_, active_uri_);
          SetStatus(Text(
              english_,
              L"Invitation created (valid for 10 minutes). Share the link, "
              L"then verify the public key before approving.",
              L"邀请已创建（10 分钟内有效）。请把链接发给新设备，核对公钥后批准。"));
          SetTimer(hwnd_, kPollTimerId, kPollIntervalMs, nullptr);
          UpdateControls();
          StartRequestsRefresh();
        });
    UpdateControls();
  }

  void OnCopyLink() {
    if (active_uri_.empty()) {
      return;
    }
    if (service_.CopyTextToClipboardLocalOnly(active_uri_)) {
      SetStatus(
          Text(english_,
               L"Pairing link copied locally. It is intentionally not synced.",
               L"配对链接已复制到本机剪贴板，且不会通过同步发送。"));
    } else {
      SetStatus(Text(english_, L"Failed to copy the pairing link.",
                     L"复制配对链接失败。"));
    }
  }

  void OnTimer() {
    if (runner_.IsBusy() || !invite_active_) {
      return;
    }
    if (IsInviteExpired()) {
      ExpireInvite();
      return;
    }
    if (requests_.empty()) {
      StartRequestsRefresh();
    }
  }

  bool IsInviteExpired() const {
    return invite_active_ && active_invite_.expires_at_unix_ms > 0 &&
           SyncService::NowUnixMs() >= active_invite_.expires_at_unix_ms;
  }

  void ExpireInvite() {
    invite_active_ = false;
    invite_expired_ = true;
    active_invite_ = InviteInfo{};
    active_uri_.clear();
    requests_.clear();
    SetText(uri_edit_, L"");
    SetText(key_edit_, L"");
    SetListItems(requests_list_, std::vector<std::wstring>());
    KillTimer(hwnd_, kPollTimerId);
    SetStatus(Text(english_,
                   L"The invitation has expired. Create a new invitation.",
                   L"当前邀请已过期，请重新创建。"));
    UpdateControls();
  }

  void StartRequestsRefresh() {
    if (runner_.IsBusy() || !invite_active_) {
      return;
    }
    if (IsInviteExpired()) {
      ExpireInvite();
      return;
    }
    const std::string invite_id = active_invite_.invite_id;
    auto rows = std::make_shared<std::vector<PairingRequestInfo>>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    runner_.Start(
        [service, invite_id, rows, error] {
          if (!service->PollPairingRequests(invite_id, *rows, *error)) {
            *error = error->empty() ? "poll_requests_failed" : *error;
          }
        },
        [this, rows, error] {
          if (!invite_active_) {
            UpdateControls();
            return;
          }
          if (!error->empty()) {
            if (requests_.empty()) {
              SetTimer(hwnd_, kPollTimerId, kPollIntervalMs, nullptr);
            }
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          requests_.clear();
          const int64_t now_ms = SyncService::NowUnixMs();
          for (auto& row : *rows) {
            if (row.expires_at <= 0 || now_ms < row.expires_at) {
              requests_.push_back(std::move(row));
            }
          }
          std::vector<std::wstring> items;
          items.reserve(requests_.size());
          for (const auto& request : requests_) {
            std::wstring line = DisplayNameOrId(
                request.display_name, request.device_id);
            line += L" [";
            line += ToWide(request.platform);
            line += L"] ";
            line += ShortDeviceId(request.device_id);
            items.push_back(std::move(line));
          }
          SetListItems(requests_list_, items);
          if (requests_.empty()) {
            SetTimer(hwnd_, kPollTimerId, kPollIntervalMs, nullptr);
            SetText(key_edit_, L"");
            SetStatus(
                Text(english_, L"Waiting for a new device to join…",
                     L"正在等待新设备提交加入请求…"));
          } else {
            KillTimer(hwnd_, kPollTimerId);
            SetStatus(
                Text(english_,
                     L"Verify the full public key on both devices before approving.",
                     L"请先在两台设备上核对完整公钥，再批准加入。"));
          }
          UpdateSelectedRequest();
          UpdateControls();
        });
    UpdateControls();
  }

  void UpdateSelectedRequest() {
    const int index = ListSelection(requests_list_);
    if (index < 0 || index >= static_cast<int>(requests_.size())) {
      SetText(key_edit_, L"");
      return;
    }
    SetText(key_edit_, requests_[index].joiner_ed25519_public_key);
  }

  void OnApprove() {
    if (runner_.IsBusy() || !invite_active_) {
      return;
    }
    const int index = ListSelection(requests_list_);
    if (index < 0 || index >= static_cast<int>(requests_.size())) {
      SetStatus(Text(english_, L"Select a pending request first.",
                     L"请先选择一条待处理请求。"));
      return;
    }
    const PairingRequestInfo request = requests_[index];
    if (request.expires_at > 0 && SyncService::NowUnixMs() >= request.expires_at) {
      SetStatus(Text(english_, L"That request has expired. Refresh requests.",
                     L"该请求已过期，请刷新请求。"));
      return;
    }
    if (request.joiner_ed25519_public_key.empty()) {
      SetStatus(
          Text(english_,
               L"The request is missing a verifiable public key. Refresh "
               L"requests before approving.",
               L"该请求缺少可核对的公钥，请刷新请求后再批准。"));
      return;
    }
    const std::wstring question =
        Text(english_,
             L"Allow this device to join?\n\nDisplay name: ",
             L"允许此设备加入设备组？\n\n设备名称：") +
        DisplayNameOrId(request.display_name, request.device_id) + L"\n" +
        Text(english_, L"Platform: ", L"平台：") + ToWide(request.platform) +
        L"\n" + Text(english_, L"Device ID: ", L"设备 ID：") +
        ToWide(request.device_id) + L"\n\n" +
        Text(english_, L"Verify this exact Ed25519 public key on the new device:",
             L"请在新设备上核对以下完整 Ed25519 公钥：") +
        L"\n" + ToWide(request.joiner_ed25519_public_key) + L"\n\n" +
        Text(english_, L"Approve only when both sides match.",
             L"仅在两端完全一致时批准。");
    if (MessageBoxW(hwnd_, question.c_str(),
                    Text(english_, L"Confirm device pairing",
                         L"确认设备配对"),
                    MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
      return;
    }

    const std::string invite_id = active_invite_.invite_id;
    const std::string request_id = request.request_id;
    const std::string join_payload = request.join_payload;
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Issuing member certificate and approving…",
                   L"正在签发成员证书并批准加入…"));
    runner_.Start(
        [service, invite_id, request_id, join_payload, error] {
          if (!service->ConfirmPairingRequest(invite_id, request_id,
                                              join_payload, *error)) {
            *error = error->empty() ? "confirm_pairing_failed" : *error;
          }
        },
        [this, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          KillTimer(hwnd_, kPollTimerId);
          invite_active_ = false;
          active_invite_ = InviteInfo{};
          requests_.clear();
          SetListItems(requests_list_, std::vector<std::wstring>());
          SetText(key_edit_, L"");
          active_uri_.clear();
          SetText(uri_edit_, L"");
          SetStatus(
              Text(english_,
                   L"Device approved and added to the group. Create a new "
                   L"invitation if you need to add another device.",
                   L"设备已批准并加入设备组。如需添加新设备，请重新创建邀请。"));
          UpdateControls();
        });
    UpdateControls();
  }

  enum : int {
    kServerEdit = 2001,
    kNameEdit = 2002,
    kCreateButton = 2003,
    kStatusLabel = 2004,
    kUriEdit = 2005,
    kCopyButton = 2006,
    kRequestsList = 2007,
    kKeyEdit = 2008,
    kRefreshButton = 2009,
    kApproveButton = 2010,
  };

  SyncService& service_;
  AsyncRunner runner_;
  bool english_ = false;
  HWND hwnd_ = nullptr;
  HWND server_edit_ = nullptr;
  HWND name_edit_ = nullptr;
  HWND create_button_ = nullptr;
  HWND status_label_ = nullptr;
  HWND uri_edit_ = nullptr;
  HWND copy_button_ = nullptr;
  HWND requests_list_ = nullptr;
  HWND key_edit_ = nullptr;
  HWND refresh_button_ = nullptr;
  HWND approve_button_ = nullptr;
  HWND close_button_ = nullptr;
  InviteInfo active_invite_;
  std::string active_uri_;
  std::vector<PairingRequestInfo> requests_;
  bool invite_active_ = false;
  bool invite_expired_ = false;
};

class JoinDialog {
 public:
  explicit JoinDialog(SyncService& service) : service_(service) {}

  INT_PTR DoModal(HWND parent) {
    english_ = IsEnglishUi();
    return ShowTemplateDialog(
        parent, Text(english_, L"Join with Pairing Link",
                     L"通过配对链接加入"),
        520, 278, &JoinDialog::DialogProc, reinterpret_cast<LPARAM>(this));
  }

 private:
  static INT_PTR CALLBACK DialogProc(HWND hwnd,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam) {
    if (message == WM_INITDIALOG) {
      auto* self = reinterpret_cast<JoinDialog*>(lparam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(self));
      if (!self) {
        return FALSE;
      }
      self->hwnd_ = hwnd;
      self->runner_.SetHwnd(hwnd);
      return self->OnInit();
    }
    auto* self = reinterpret_cast<JoinDialog*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
      return FALSE;
    }
    if (message == kAsyncDoneMessage) {
      self->runner_.Complete();
      return TRUE;
    }
    if (message == WM_TIMER && wparam == kPollTimerId) {
      self->OnTimer();
      return TRUE;
    }
    if (message == WM_COMMAND) {
      self->OnCommand(LOWORD(wparam), HIWORD(wparam));
      return TRUE;
    }
    if (message == WM_CLOSE) {
      self->OnClose();
      return TRUE;
    }
    return FALSE;
  }

  INT_PTR OnInit() {
    CreateControl(
        hwnd_, L"STATIC",
        Text(english_, L"Paste the pairing link generated by the owner device:",
             L"粘贴群主设备生成的一次性配对链接："),
        SS_LEFT, 0, 10, 10, 500, 11, 0);
    uri_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
        WS_EX_CLIENTEDGE, 10, 23, 500, 48, kUriEdit);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Display name:", L"设备显示名称："),
                  SS_LEFT, 0, 10, 80, 300, 11, 0);
    name_edit_ = CreateControl(
        hwnd_, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        10, 93, 300, 14, kNameEdit);
    submit_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Submit join request", L"提交加入请求"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 320, 92, 190, 16, kSubmitButton);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_,
                       L"Your local Ed25519 public key (verify on owner device):",
                       L"本机 Ed25519 公钥（请在群主设备上核对）："),
                  SS_LEFT, 0, 10, 118, 500, 11, 0);
    own_key_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL |
            WS_VSCROLL,
        WS_EX_CLIENTEDGE, 10, 131, 500, 40, kOwnKeyEdit);
    status_label_ = CreateControl(hwnd_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX,
                                  0, 10, 179, 500, 32, kStatusLabel);
    check_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Check approval", L"检查是否已批准"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 10, 219, 180, 18, kCheckButton);
    close_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Close", L"关闭"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 410, 248, 100, 18, IDCANCEL);
    SetText(name_edit_, SyncService::DefaultDisplayName());
    UpdateControls();
    SetFocus(uri_edit_);
    return TRUE;
  }

  void OnCommand(UINT id, UINT code) {
    if (id == IDCANCEL && code == BN_CLICKED) {
      OnClose();
      return;
    }
    if (id == kSubmitButton && code == BN_CLICKED) {
      OnSubmit();
      return;
    }
    if (id == kCheckButton && code == BN_CLICKED) {
      StartPoll();
    }
  }

  void OnClose() {
    if (runner_.IsBusy()) {
      SetStatus(Text(english_, L"Please wait for the current request to finish.",
                     L"请等待当前网络请求完成。"));
      return;
    }
    EndDialog(hwnd_, IDCANCEL);
  }

  void SetStatus(const std::wstring& text) { SetText(status_label_, text); }

  void UpdateControls() {
    const bool busy = runner_.IsBusy();
    EnableWindow(uri_edit_, !busy && !confirmed_);
    EnableWindow(name_edit_, !busy && !confirmed_ && !waiting_);
    EnableWindow(submit_button_, !busy && !confirmed_ && !waiting_);
    EnableWindow(check_button_, !busy && waiting_ && !confirmed_);
    EnableWindow(close_button_, !busy);
  }

  void OnSubmit() {
    if (runner_.IsBusy() || waiting_ || confirmed_) {
      return;
    }
    const std::string uri = WindowTextUtf8(uri_edit_);
    if (uri.empty()) {
      SetStatus(Text(english_, L"Paste a rimeflow://pair?... link first.",
                     L"请先粘贴 rimeflow://pair?... 配对链接。"));
      return;
    }
    std::string display_name = WindowTextUtf8(name_edit_);
    if (display_name.empty()) {
      display_name = SyncService::DefaultDisplayName();
    }
    auto session = std::make_shared<JoinSessionInfo>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Submitting join request…",
                   L"正在提交加入请求…"));
    runner_.Start(
        [service, uri, display_name, session, error] {
          if (!service->JoinByUri(uri, display_name, *session, *error)) {
            *error = error->empty() ? "join_failed" : *error;
          }
        },
        [this, session, error] {
          if (!error->empty()) {
            waiting_ = false;
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          session_ = *session;
          waiting_ = true;
          SetText(own_key_edit_, session_.local_ed25519_public_key);
          SetStatus(Text(
              english_,
              L"Request submitted. Ask the owner to verify the full public "
              L"key and approve; this window will check automatically.",
              L"请求已提交。请在群主设备核对完整公钥并批准；本窗口会自动检查结果。"));
          SetTimer(hwnd_, kPollTimerId, kPollIntervalMs, nullptr);
          UpdateControls();
        });
    UpdateControls();
  }

  void OnTimer() {
    if (!runner_.IsBusy() && waiting_) {
      StartPoll();
    }
  }

  void StartPoll() {
    if (runner_.IsBusy() || !waiting_) {
      return;
    }
    if (session_.expires_at > 0 &&
        SyncService::NowUnixMs() >= session_.expires_at) {
      waiting_ = false;
      KillTimer(hwnd_, kPollTimerId);
      SetStatus(Text(english_, L"The pairing request expired. Submit a new one.",
                     L"配对请求已过期，请重新提交。"));
      UpdateControls();
      return;
    }
    const std::string attempt_json = session_.attempt_json;
    auto result = std::make_shared<JoinPollResult>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    runner_.Start(
        [service, attempt_json, result, error] {
          if (!service->PollJoinStatus(attempt_json, *result, *error)) {
            *error = error->empty() ? "poll_join_failed" : *error;
          }
        },
        [this, result, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          if (result->status == "confirmed") {
            waiting_ = false;
            confirmed_ = true;
            KillTimer(hwnd_, kPollTimerId);
            SetStatus(Text(english_,
                           L"Pairing confirmed. Clipboard sync is ready.",
                           L"配对已确认，剪贴板同步已就绪。"));
          } else if (result->status == "rejected") {
            waiting_ = false;
            KillTimer(hwnd_, kPollTimerId);
            SetStatus(Text(english_, L"The owner rejected this request.",
                           L"群主已拒绝本次加入请求。"));
          } else if (result->status == "expired") {
            waiting_ = false;
            KillTimer(hwnd_, kPollTimerId);
            SetStatus(Text(english_, L"The pairing request expired.",
                           L"配对请求已过期，请重新提交。"));
          } else {
            SetStatus(
                Text(english_,
                     L"Still waiting for the owner to approve the request…",
                     L"仍在等待群主批准加入请求…"));
          }
          UpdateControls();
        });
    UpdateControls();
  }

  enum : int {
    kUriEdit = 2101,
    kNameEdit = 2102,
    kSubmitButton = 2103,
    kOwnKeyEdit = 2104,
    kStatusLabel = 2105,
    kCheckButton = 2106,
  };

  SyncService& service_;
  AsyncRunner runner_;
  bool english_ = false;
  HWND hwnd_ = nullptr;
  HWND uri_edit_ = nullptr;
  HWND name_edit_ = nullptr;
  HWND submit_button_ = nullptr;
  HWND own_key_edit_ = nullptr;
  HWND status_label_ = nullptr;
  HWND check_button_ = nullptr;
  HWND close_button_ = nullptr;
  JoinSessionInfo session_;
  bool waiting_ = false;
  bool confirmed_ = false;
};

class SyncCenterDialog {
 public:
  explicit SyncCenterDialog(SyncService& service) : service_(service) {}

  INT_PTR DoModal(HWND parent) {
    english_ = IsEnglishUi();
    return ShowTemplateDialog(
        parent, Text(english_, L"RimeFlow Devices and Clipboard History",
                     L"RimeFlow 设备与剪贴板历史"),
        700, 340, &SyncCenterDialog::DialogProc,
        reinterpret_cast<LPARAM>(this));
  }

 private:
  static INT_PTR CALLBACK DialogProc(HWND hwnd,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam) {
    if (message == WM_INITDIALOG) {
      auto* self = reinterpret_cast<SyncCenterDialog*>(lparam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(self));
      if (!self) {
        return FALSE;
      }
      self->hwnd_ = hwnd;
      self->runner_.SetHwnd(hwnd);
      return self->OnInit();
    }
    auto* self = reinterpret_cast<SyncCenterDialog*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
      return FALSE;
    }
    if (message == kAsyncDoneMessage) {
      self->runner_.Complete();
      return TRUE;
    }
    if (message == WM_COMMAND) {
      self->OnCommand(LOWORD(wparam), HIWORD(wparam));
      return TRUE;
    }
    if (message == WM_CLOSE) {
      self->OnClose();
      return TRUE;
    }
    return FALSE;
  }

  INT_PTR OnInit() {
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Devices (select a peer to revoke):",
                       L"设备列表（选择其他设备后可撤销）："),
                  SS_LEFT, 0, 10, 10, 330, 11, 0);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Clipboard history:", L"剪贴板历史："),
                  SS_LEFT, 0, 360, 10, 330, 11, 0);
    devices_list_ = CreateControl(
        hwnd_, L"LISTBOX", L"",
        LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER |
            WS_TABSTOP,
        WS_EX_CLIENTEDGE, 10, 23, 330, 165, kDevicesList);
    history_list_ = CreateControl(
        hwnd_, L"LISTBOX", L"",
        LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER |
            WS_TABSTOP,
        WS_EX_CLIENTEDGE, 360, 23, 330, 165, kHistoryList);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Selected clipboard text:",
                       L"所选剪贴板内容："),
                  SS_LEFT, 0, 10, 195, 680, 11, 0);
    preview_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL |
            WS_VSCROLL,
        WS_EX_CLIENTEDGE, 10, 208, 680, 56, kPreviewEdit);
    refresh_devices_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Refresh devices", L"刷新设备"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 10, 273, 145, 16, kRefreshDevices);
    revoke_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Revoke selected", L"撤销所选设备"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 165, 273, 145, 16, kRevokeButton);
    refresh_history_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Refresh history", L"刷新历史"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 360, 273, 105, 16, kRefreshHistory);
    pull_history_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Pull pending", L"立即拉取"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 470, 273, 105, 16, kPullHistory);
    copy_history_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Copy selected", L"复制所选"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 580, 273, 110, 16, kCopyHistory);
    status_label_ = CreateControl(hwnd_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX,
                                  0, 10, 298, 560, 28, kStatusLabel);
    close_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Close", L"关闭"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 600, 312, 90, 18, IDCANCEL);

    if (!service_.IsCoreLoaded()) {
      SetStatus(Text(english_, L"RimeFlow sync core is unavailable.",
                     L"RimeFlow 同步核心不可用。"));
    } else {
      LoadDevices();
      LoadHistory();
      SetStatus(Text(english_,
                     L"Use clipboard history carefully; clipboard text is only "
                     L"kept in memory for this session.",
                     L"请谨慎处理剪贴板历史；内容仅在本次运行期间保存在内存中。"));
    }
    UpdateControls();
    return TRUE;
  }

  void OnCommand(UINT id, UINT code) {
    if (id == IDCANCEL && code == BN_CLICKED) {
      OnClose();
      return;
    }
    if (id == kRefreshDevices && code == BN_CLICKED) {
      StartRefreshDevices();
      return;
    }
    if (id == kRevokeButton && code == BN_CLICKED) {
      OnRevoke();
      return;
    }
    if (id == kRefreshHistory && code == BN_CLICKED) {
      LoadHistory();
      SetStatus(Text(english_, L"Clipboard history refreshed.",
                     L"剪贴板历史已刷新。"));
      return;
    }
    if (id == kPullHistory && code == BN_CLICKED) {
      StartPullPending();
      return;
    }
    if (id == kCopyHistory && code == BN_CLICKED) {
      OnCopyHistory();
      return;
    }
    if (id == kDevicesList && code == LBN_SELCHANGE) {
      UpdateControls();
      return;
    }
    if (id == kHistoryList && code == LBN_SELCHANGE) {
      UpdatePreview();
      UpdateControls();
    }
  }

  void OnClose() {
    if (runner_.IsBusy()) {
      SetStatus(Text(english_, L"Please wait for the current request to finish.",
                     L"请等待当前网络请求完成。"));
      return;
    }
    EndDialog(hwnd_, IDCANCEL);
  }

  void SetStatus(const std::wstring& text) { SetText(status_label_, text); }

  void LoadDevices() {
    peers_.clear();
    std::string error;
    const bool ok = service_.GetDevices(peers_, error);
    const auto status = service_.GetStatus();
    self_device_id_ = status.device_id;
    std::vector<std::wstring> items;
    if (!ok) {
      SetStatus(DescribeError(error, english_));
    } else {
      items.reserve(peers_.size());
      for (const auto& peer : peers_) {
        std::wstring line = DisplayNameOrId(peer.display_name, peer.device_id);
        line += L" [";
        line += ToWide(peer.platform);
        line += L"] ";
        line += ShortDeviceId(peer.device_id);
        if (!self_device_id_.empty() &&
            peer.device_id == self_device_id_) {
          line += Text(english_, L" (this device)", L"（本机）");
        } else if (peer.status != "active" && !peer.status.empty()) {
          line += L" [";
          line += ToWide(peer.status);
          line += L"]";
        }
        items.push_back(std::move(line));
      }
    }
    SetListItems(devices_list_, items);
    if (!items.empty()) {
      SendMessageW(devices_list_, LB_SETCURSEL, 0, 0);
    }
    UpdateControls();
  }

  void LoadHistory() {
    history_ = service_.GetClipboardHistory();
    std::vector<std::wstring> items;
    items.reserve(history_.size());
    for (const auto& entry : history_) {
      std::wstring line = L"[";
      line += DisplayNameOrId(entry.sender_display_name,
                              entry.sender_device_id);
      line += L"] ";
      line += Shorten(ToWide(entry.text), 64);
      items.push_back(std::move(line));
    }
    SetListItems(history_list_, items);
    if (!items.empty()) {
      SendMessageW(history_list_, LB_SETCURSEL, 0, 0);
    }
    UpdatePreview();
    UpdateControls();
  }

  void UpdatePreview() {
    const int index = ListSelection(history_list_);
    if (index < 0 || index >= static_cast<int>(history_.size())) {
      SetText(preview_edit_, L"");
      return;
    }
    SetText(preview_edit_, history_[index].text);
  }

  void UpdateControls() {
    const bool busy = runner_.IsBusy();
    const bool core = service_.IsCoreLoaded();
    const int device_index = ListSelection(devices_list_);
    bool can_revoke = false;
    if (!busy && core && device_index >= 0 &&
        device_index < static_cast<int>(peers_.size())) {
      const auto& peer = peers_[device_index];
      can_revoke = peer.status == "active" &&
                   (self_device_id_.empty() ||
                    peer.device_id != self_device_id_);
    }
    EnableWindow(refresh_devices_button_, !busy && core);
    EnableWindow(revoke_button_, can_revoke);
    EnableWindow(refresh_history_button_, !busy);
    EnableWindow(pull_history_button_, !busy && core);
    EnableWindow(copy_history_button_,
                 !busy && ListSelection(history_list_) >= 0 &&
                     ListSelection(history_list_) <
                         static_cast<int>(history_.size()));
    EnableWindow(devices_list_, !busy);
    EnableWindow(history_list_, !busy);
    EnableWindow(close_button_, !busy);
  }

  void StartRefreshDevices() {
    if (runner_.IsBusy() || !service_.IsCoreLoaded()) {
      return;
    }
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Refreshing device list…", L"正在刷新设备列表…"));
    runner_.Start(
        [service, error] {
          if (!service->RefreshDevices(*error)) {
            *error = error->empty() ? "refresh_devices_failed" : *error;
          }
        },
        [this, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
          } else {
            LoadDevices();
            SetStatus(Text(english_, L"Device list refreshed.",
                           L"设备列表已刷新。"));
          }
          UpdateControls();
        });
    UpdateControls();
  }

  void OnRevoke() {
    if (runner_.IsBusy()) {
      return;
    }
    const int index = ListSelection(devices_list_);
    if (index < 0 || index >= static_cast<int>(peers_.size())) {
      return;
    }
    const PeerInfo peer = peers_[index];
    if (!self_device_id_.empty() && peer.device_id == self_device_id_) {
      SetStatus(Text(english_, L"This device cannot revoke itself.",
                     L"不能撤销当前设备。"));
      return;
    }
    const std::wstring question =
        Text(english_, L"Revoke this device?\n\n", L"撤销以下设备？\n\n") +
        DisplayNameOrId(peer.display_name, peer.device_id) + L"\n" +
        Text(english_, L"Device ID: ", L"设备 ID：") +
        ToWide(peer.device_id) + L"\n\n" +
        Text(english_,
             L"The device will be disconnected and cannot receive clipboard "
             L"messages until it pairs again.",
             L"该设备会立即断开连接，重新配对前无法继续接收剪贴板消息。");
    if (MessageBoxW(hwnd_, question.c_str(),
                    Text(english_, L"Confirm device revocation",
                         L"确认撤销设备"),
                    MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
      return;
    }

    const std::string device_id = peer.device_id;
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Revoking device…", L"正在撤销设备…"));
    runner_.Start(
        [service, device_id, error] {
          if (!service->RevokeDevice(device_id, *error)) {
            *error = error->empty() ? "revoke_device_failed" : *error;
          }
        },
        [this, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
          } else {
            LoadDevices();
            SetStatus(Text(english_, L"Device revoked.", L"设备已撤销。"));
          }
          UpdateControls();
        });
    UpdateControls();
  }

  void StartPullPending() {
    if (runner_.IsBusy() || !service_.IsCoreLoaded()) {
      return;
    }
    auto received = std::make_shared<std::vector<ClipboardHistoryEntry>>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Pulling pending clipboard messages…",
                   L"正在拉取待处理剪贴板消息…"));
    runner_.Start(
        [service, received, error] {
          if (!service->PullPendingNow(*received, *error)) {
            *error = error->empty() ? "pull_pending_failed" : *error;
          }
        },
        [this, received, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
          } else {
            LoadHistory();
            const std::wstring message =
                Text(english_, L"Pulled ", L"已拉取 ") +
                std::to_wstring(received->size()) +
                Text(english_, L" clipboard message(s).",
                     L" 条剪贴板消息。");
            SetStatus(message);
          }
          UpdateControls();
        });
    UpdateControls();
  }

  void OnCopyHistory() {
    const int index = ListSelection(history_list_);
    if (index < 0 || index >= static_cast<int>(history_.size())) {
      return;
    }
    if (service_.CopyHistoryEntryToClipboard(history_[index])) {
      SetStatus(Text(english_,
                     L"Selected clipboard text copied to the system clipboard.",
                     L"已将所选内容复制到系统剪贴板。"));
    } else {
      SetStatus(Text(english_, L"Failed to copy the selected entry.",
                     L"复制所选内容失败。"));
    }
  }

  enum : int {
    kDevicesList = 2201,
    kHistoryList = 2202,
    kPreviewEdit = 2203,
    kRefreshDevices = 2204,
    kRevokeButton = 2205,
    kRefreshHistory = 2206,
    kPullHistory = 2207,
    kCopyHistory = 2208,
    kStatusLabel = 2209,
  };

  SyncService& service_;
  AsyncRunner runner_;
  bool english_ = false;
  HWND hwnd_ = nullptr;
  HWND devices_list_ = nullptr;
  HWND history_list_ = nullptr;
  HWND preview_edit_ = nullptr;
  HWND refresh_devices_button_ = nullptr;
  HWND revoke_button_ = nullptr;
  HWND refresh_history_button_ = nullptr;
  HWND pull_history_button_ = nullptr;
  HWND copy_history_button_ = nullptr;
  HWND status_label_ = nullptr;
  HWND close_button_ = nullptr;
  std::string self_device_id_;
  std::vector<PeerInfo> peers_;
  std::vector<ClipboardHistoryEntry> history_;
};

}  // namespace

void RimeFlowSyncUi::ShowInviteDialog(SyncService& service, HWND parent) {
  InviteDialog dialog(service);
  dialog.DoModal(parent);
}

void RimeFlowSyncUi::ShowJoinDialog(SyncService& service, HWND parent) {
  JoinDialog dialog(service);
  dialog.DoModal(parent);
}

void RimeFlowSyncUi::ShowSyncCenterDialog(SyncService& service, HWND parent) {
  SyncCenterDialog dialog(service);
  dialog.DoModal(parent);
}

#endif  // RIMEFLOW_BUILD
