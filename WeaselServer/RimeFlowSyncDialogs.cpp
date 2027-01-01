#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSyncDialogs.h"
#include "RimeFlowSyncService.h"
#include "qrcodegen.hpp"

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
using rimeflow::sync::LanInviteInfo;
using rimeflow::sync::LanJoinInfo;
using rimeflow::sync::LanJoinResult;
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

std::string TrimWhitespace(const std::string& input) {
  size_t start = 0;
  while (start < input.size() &&
         (input[start] == ' ' || input[start] == '\t' ||
          input[start] == '\r' || input[start] == '\n')) {
    ++start;
  }
  size_t end = input.size();
  while (end > start &&
         (input[end - 1] == ' ' || input[end - 1] == '\t' ||
          input[end - 1] == '\r' || input[end - 1] == '\n')) {
    --end;
  }
  return input.substr(start, end - start);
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
  if (code == "invalid_state") {
    return Text(english,
                L"This action is not allowed in the current state (this "
                L"device may already be in a group, or is not the owner).",
                L"当前状态不允许此操作（可能已加入其他设备组，或本机不是群主）。");
  }
  if (code == "invalid_invite") {
    return Text(english, L"The pairing link is invalid or already used.",
                L"配对链接无效或已经使用，请重新生成。");
  }
  if (code == "expired") {
    return Text(english, L"The pairing link has expired.",
                L"配对链接已过期，请重新生成。");
  }
  if (code == "already_paired") {
    return Text(english,
                L"This device is already in a group. Reset local pairing "
                L"state before joining another group.",
                L"本机已加入设备组，请先重置本地配对状态再加入其他设备组。");
  }
  if (code == "relay_not_configured") {
    return Text(english, L"This action requires a self-hosted relay server.",
                L"该操作需要先配置自建中继服务器。");
  }
  return ToWide(code);
}

struct QrBitmapResult {
  HBITMAP bitmap = nullptr;
  bool too_large = false;
};

QrBitmapResult RenderQrBitmap(const std::string& text, int target_px) {
  QrBitmapResult result;
  if (text.empty()) {
    return result;
  }
  try {
    const auto ecc = text.size() > 2000 ? qrcodegen::QrCode::Ecc::LOW
                                        : qrcodegen::QrCode::Ecc::MEDIUM;
    const qrcodegen::QrCode qr =
        qrcodegen::QrCode::encodeText(text.c_str(), ecc);
    const int quiet = 4;
    const int modules = qr.getSize() + quiet * 2;
    int scale = target_px / modules;
    if (scale < 1) {
      scale = 1;
    }
    const int size_px = modules * scale;
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size_px;
    bmi.bmiHeader.biHeight = -size_px;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp =
        CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
      if (bmp) {
        DeleteObject(bmp);
      }
      return result;
    }
    std::uint32_t* pixels = static_cast<std::uint32_t*>(bits);
    std::fill(pixels, pixels + static_cast<size_t>(size_px) * size_px,
              0x00FFFFFFu);
    for (int y = 0; y < qr.getSize(); ++y) {
      for (int x = 0; x < qr.getSize(); ++x) {
        if (!qr.getModule(x, y)) {
          continue;
        }
        const int x0 = (x + quiet) * scale;
        const int y0 = (y + quiet) * scale;
        for (int dy = 0; dy < scale; ++dy) {
          std::uint32_t* row = pixels + (y0 + dy) * size_px + x0;
          for (int dx = 0; dx < scale; ++dx) {
            row[dx] = 0x00000000u;
          }
        }
      }
    }
    result.bitmap = bmp;
  } catch (const std::exception&) {
    result.too_large = true;
  }
  return result;
}

class TextPromptDialog {
 public:
  static bool Run(HWND parent,
                  const wchar_t* title,
                  const wchar_t* label,
                  const wchar_t* ok_text,
                  std::wstring& out) {
    PromptParams params;
    params.label = label;
    params.ok_text = ok_text;
    const INT_PTR result = ShowTemplateDialog(
        parent, title, 430, 92, &TextPromptDialog::Proc,
        reinterpret_cast<LPARAM>(&params));
    if (result == IDOK) {
      out = params.value;
      return true;
    }
    return false;
  }

 private:
  struct PromptParams {
    const wchar_t* label = L"";
    const wchar_t* ok_text = L"OK";
    std::wstring value;
  };

  static INT_PTR CALLBACK Proc(HWND hwnd,
                               UINT message,
                               WPARAM wparam,
                               LPARAM lparam) {
    auto* params = reinterpret_cast<PromptParams*>(
        GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_INITDIALOG) {
      params = reinterpret_cast<PromptParams*>(lparam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(params));
      CreateControl(hwnd, L"STATIC", params->label, SS_LEFT, 0, 10, 10, 410,
                    12, 0);
      HWND edit = CreateControl(hwnd, L"EDIT", L"",
                                ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
                                10, 26, 410, 14, kEditId);
      CreateControl(hwnd, L"BUTTON", params->ok_text,
                    BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 250, 54, 80, 16, IDOK);
      CreateControl(hwnd, L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0,
                    336, 54, 84, 16, IDCANCEL);
      SetFocus(edit);
      return FALSE;
    }
    if (!params) {
      return FALSE;
    }
    if (message == WM_COMMAND) {
      const UINT id = LOWORD(wparam);
      if (id == IDOK) {
        params->value = WindowText(GetDlgItem(hwnd, kEditId));
        EndDialog(hwnd, IDOK);
        return TRUE;
      }
      if (id == IDCANCEL) {
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
      }
    }
    if (message == WM_CLOSE) {
      EndDialog(hwnd, IDCANCEL);
      return TRUE;
    }
    return FALSE;
  }

  enum : int { kEditId = 4301 };
};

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

class LanOwnerDialog {
 public:
  explicit LanOwnerDialog(SyncService& service) : service_(service) {}

  INT_PTR DoModal(HWND parent) {
    english_ = IsEnglishUi();
    const INT_PTR result = ShowTemplateDialog(
        parent,
        Text(english_, L"RimeFlow LAN Pairing", L"RimeFlow 局域网配对"),
        520, 400, &LanOwnerDialog::DialogProc,
        reinterpret_cast<LPARAM>(this));
    if (qr_bitmap_) {
      DeleteObject(qr_bitmap_);
      qr_bitmap_ = nullptr;
    }
    return result;
  }

 private:
  static INT_PTR CALLBACK DialogProc(HWND hwnd,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam) {
    if (message == WM_INITDIALOG) {
      auto* self = reinterpret_cast<LanOwnerDialog*>(lparam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(self));
      if (!self) {
        return FALSE;
      }
      self->hwnd_ = hwnd;
      self->runner_.SetHwnd(hwnd);
      return self->OnInit();
    }
    auto* self = reinterpret_cast<LanOwnerDialog*>(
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
    CreateChildren();
    SetText(name_edit_, SyncService::DefaultDisplayName());
    SetStatus(Text(
        english_,
        L"Enter a device name and click \"Create invite QR code\". No server "
        L"is required; both devices should be on the same Wi-Fi.",
        L"填写设备名称后点击「生成邀请二维码」。无需服务器，两台设备需在同一 Wi-Fi 或同一局域网。"));
    UpdateControls();
    SetFocus(create_button_);
    return TRUE;
  }

  void CreateChildren() {
    CreateControl(
        hwnd_, L"STATIC",
        Text(english_, L"Same Wi-Fi pair (no server required)",
             L"同一 Wi-Fi 局域网配对（无需服务器）"),
        SS_LEFT, 0, 10, 8, 500, 11, 0);
    CreateControl(
        hwnd_, L"STATIC",
        Text(english_,
             L"1) Create an invite  2) The other device joins with the link "
             L"and sends back its join link  3) Verify the public key here  "
             L"4) Send the confirmation link back to finish.",
             L"1) 生成邀请  2) 对方在「通过链接加入」粘贴邀请链接并把加入链接发回  "
             L"3) 在此核对公钥并确认  4) 把确认链接发回对方完成配对"),
        SS_LEFT, 0, 10, 21, 500, 22, 0);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Display name:", L"设备显示名称："),
                  SS_LEFT, 0, 10, 47, 200, 11, 0);
    name_edit_ = CreateControl(
        hwnd_, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        10, 59, 240, 14, kNameEdit);
    create_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Create invite QR code", L"生成邀请二维码"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 260, 57, 160, 16, kCreateButton);
    status_label_ = CreateControl(hwnd_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX,
                                  0, 10, 78, 500, 30, kStatusLabel);
    qr_static_ = CreateControl(hwnd_, L"STATIC", L"",
                               SS_BITMAP | SS_CENTERIMAGE, 0, 10, 114, 150,
                               150, kQrStatic);
    qr_note_ = CreateControl(hwnd_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0,
                             10, 268, 150, 28, kQrNote);
    CreateControl(hwnd_, L"STATIC",
                  Text(english_, L"Pairing link (do not share publicly):",
                       L"配对链接（请勿公开分享）："),
                  SS_LEFT, 0, 170, 114, 340, 11, 0);
    uri_edit_ = CreateControl(
        hwnd_, L"EDIT", L"",
        ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | ES_NOHIDESEL |
            WS_VSCROLL,
        WS_EX_CLIENTEDGE, 170, 127, 340, 50, kUriEdit);
    copy_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Copy link", L"复制链接"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 170, 184, 130, 16, kCopyButton);
    paste_join_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Paste join link and confirm…",
             L"粘贴对方加入链接并确认…"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 306, 184, 204, 16, kPasteJoinButton);
    CreateControl(
        hwnd_, L"STATIC",
        Text(english_,
             L"After the other device accepts the invite, paste its "
             L"rimeflow://lan-pair-join link here and verify the full Ed25519 "
             L"public key before approving.",
             L"对方用本邀请生成加入链接后，请粘贴它的 rimeflow://lan-pair-join 链接，"
             L"核对完整 Ed25519 公钥后再确认加入。"),
        SS_LEFT, 0, 170, 208, 340, 48, 0);
    relay_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Use self-hosted relay server…",
             L"改用自建中继服务器…"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 10, 374, 190, 16, kRelayButton);
    close_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Close", L"关闭"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 420, 374, 90, 16, IDCANCEL);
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
    if (id == kPasteJoinButton && code == BN_CLICKED) {
      OnPasteJoin();
      return;
    }
    if (id == kRelayButton && code == BN_CLICKED) {
      if (runner_.IsBusy()) {
        return;
      }
      EndDialog(hwnd_, IDRETRY);
    }
  }

  void OnClose() {
    if (runner_.IsBusy()) {
      SetStatus(Text(english_,
                     L"Please wait for the current operation to finish.",
                     L"请等待当前操作完成。"));
      return;
    }
    EndDialog(hwnd_, IDCANCEL);
  }

  void SetStatus(const std::wstring& text) { SetText(status_label_, text); }

  void SetQrBitmap(HBITMAP bmp) {
    HBITMAP old = qr_bitmap_;
    qr_bitmap_ = bmp;
    if (qr_static_) {
      SendMessageW(qr_static_, STM_SETIMAGE, IMAGE_BITMAP,
                   reinterpret_cast<LPARAM>(bmp));
    }
    if (old) {
      DeleteObject(old);
    }
  }

  void ShowQr(const std::string& uri) {
    QrBitmapResult qr = RenderQrBitmap(uri, 210);
    SetQrBitmap(qr.bitmap);
    if (qr.bitmap) {
      SetText(qr_note_, L"");
    } else if (qr.too_large) {
      SetText(qr_note_,
              Text(english_,
                   L"Link is too long for a QR code; copy the link instead.",
                   L"链接较长，无法完整生成二维码，请直接复制链接发送给对方。"));
    } else {
      SetText(qr_note_,
              Text(english_, L"QR code unavailable; copy the link instead.",
                   L"二维码生成失败，请直接复制链接发送给对方。"));
    }
  }

  void UpdateControls() {
    const bool busy = runner_.IsBusy();
    const bool expired = lan_pending_ && expires_at_ > 0 &&
                         SyncService::NowUnixMs() >= expires_at_;
    EnableWindow(name_edit_, !busy);
    EnableWindow(create_button_, !busy);
    EnableWindow(copy_button_, !busy && !active_uri_.empty());
    EnableWindow(paste_join_button_, !busy && lan_pending_ && !expired);
    EnableWindow(relay_button_, !busy);
    EnableWindow(close_button_, !busy);
  }

  void OnCreateInvite() {
    if (runner_.IsBusy()) {
      return;
    }
    std::string display_name = WindowTextUtf8(name_edit_);
    if (display_name.empty()) {
      display_name = SyncService::DefaultDisplayName();
    }
    auto invite = std::make_shared<LanInviteInfo>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Creating a LAN invitation…",
                   L"正在生成局域网邀请…"));
    runner_.Start(
        [service, display_name, invite, error] {
          if (!service->CreateLanInvite(display_name, *invite, *error)) {
            *error = error->empty() ? "create_lan_invite_failed" : *error;
          }
        },
        [this, invite, error] {
          if (!error->empty()) {
            active_uri_.clear();
            lan_pending_ = false;
            expires_at_ = 0;
            SetText(uri_edit_, L"");
            SetQrBitmap(nullptr);
            SetText(qr_note_, L"");
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          active_uri_ = invite->uri;
          lan_pending_ = true;
          expires_at_ = invite->expires_at_unix_ms;
          SetText(uri_edit_, active_uri_);
          ShowQr(active_uri_);
          SetStatus(Text(
              english_,
              L"LAN invitation created. Ask the other device to join with "
              L"this link (or scan the QR code), then paste the join link it "
              L"gives you here.",
              L"局域网邀请已生成。请让对方扫描二维码或在「通过链接加入」粘贴本邀请链接，"
              L"再把对方生成的加入链接发回，点击「粘贴对方加入链接并确认…」。"));
          UpdateControls();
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

  void OnPasteJoin() {
    if (runner_.IsBusy() || !lan_pending_) {
      return;
    }
    if (expires_at_ > 0 && SyncService::NowUnixMs() >= expires_at_) {
      lan_pending_ = false;
      SetStatus(Text(english_,
                     L"The invitation has expired. Create a new invitation.",
                     L"当前邀请已过期，请重新生成。"));
      UpdateControls();
      return;
    }
    std::wstring join_uri_wide;
    if (!TextPromptDialog::Run(
            hwnd_,
            Text(english_, L"Paste join link", L"粘贴加入链接"),
            Text(english_,
                 L"Paste the rimeflow://lan-pair-join?data=... link from the "
                 L"other device:",
                 L"请粘贴另一台设备生成的 rimeflow://lan-pair-join?data=... 加入链接："),
            Text(english_, L"Next", L"下一步"), join_uri_wide)) {
      return;
    }
    const std::string join_uri = TrimWhitespace(ToUtf8(join_uri_wide));
    if (join_uri.empty()) {
      return;
    }
    auto info = std::make_shared<LanJoinInfo>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Checking the join link…",
                   L"正在核对加入链接…"));
    runner_.Start(
        [service, join_uri, info, error] {
          if (!service->InspectLanJoin(join_uri, *info, *error)) {
            *error = error->empty() ? "invalid_lan_join" : *error;
          }
        },
        [this, join_uri, info, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          std::wstring question = Text(english_, L"Allow this device to join?",
                                       L"允许此设备加入设备组？");
          question += L"\n\n";
          question += Text(english_, L"Display name: ", L"设备名称：");
          question += DisplayNameOrId(info->display_name, info->device_id);
          question += L"\n";
          question += Text(english_, L"Platform: ", L"平台：");
          question += ToWide(info->platform);
          question += L"\n";
          question += Text(english_, L"Device ID: ", L"设备 ID：");
          question += ToWide(info->device_id);
          question += L"\n\n";
          question += Text(english_,
                           L"Verify this exact Ed25519 public key on the other "
                           L"device:",
                           L"请核对另一台设备上显示的完整 Ed25519 公钥：");
          question += L"\n";
          question += ToWide(info->ed25519_public_key);
          question += L"\n\n";
          question += Text(english_, L"Approve only when both sides match.",
                           L"仅在两端完全一致时确认加入。");
          if (MessageBoxW(hwnd_, question.c_str(),
                          Text(english_, L"Confirm LAN pairing",
                               L"确认局域网配对"),
                          MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) !=
              IDOK) {
            SetStatus(Text(english_,
                           L"Cancelled. You can paste the join link again.",
                           L"已取消确认，可重新粘贴加入链接。"));
            UpdateControls();
            return;
          }
          auto confirm_uri = std::make_shared<std::string>();
          SyncService* confirm_service = &service_;
          SetStatus(Text(english_,
                         L"Issuing member certificate and confirming…",
                         L"正在签发成员证书并确认加入…"));
          runner_.Start(
              [confirm_service, join_uri, confirm_uri, error] {
                error->clear();
                if (!confirm_service->ConfirmLanJoin(join_uri, *confirm_uri,
                                                     *error)) {
                  *error = error->empty() ? "confirm_lan_join_failed" : *error;
                }
              },
              [this, confirm_uri, error] {
                if (!error->empty()) {
                  SetStatus(DescribeError(*error, english_));
                  UpdateControls();
                  return;
                }
                active_uri_ = *confirm_uri;
                lan_pending_ = false;
                SetText(uri_edit_, active_uri_);
                ShowQr(active_uri_);
                std::vector<PeerInfo> peers;
                std::string ignore;
                const size_t count =
                    service_.GetDevices(peers, ignore) ? peers.size() : 0;
                std::wstring message =
                    Text(english_,
                         L"Device approved. Send the confirmation link back "
                         L"to the other device to finish pairing.",
                         L"已确认加入。请把确认链接发回给对方设备，对方粘贴后即可完成配对。");
                if (count > 0) {
                  message += L" (";
                  message += std::to_wstring(count);
                  message += Text(english_, L" devices)", L" 台设备)");
                }
                SetStatus(message);
                UpdateControls();
              });
          UpdateControls();
        });
    UpdateControls();
  }

  enum : int {
    kNameEdit = 2201,
    kCreateButton = 2202,
    kStatusLabel = 2203,
    kQrStatic = 2204,
    kUriEdit = 2205,
    kCopyButton = 2206,
    kPasteJoinButton = 2207,
    kQrNote = 2208,
    kRelayButton = 2209,
  };

  SyncService& service_;
  AsyncRunner runner_;
  bool english_ = false;
  HWND hwnd_ = nullptr;
  HWND name_edit_ = nullptr;
  HWND create_button_ = nullptr;
  HWND status_label_ = nullptr;
  HWND qr_static_ = nullptr;
  HWND qr_note_ = nullptr;
  HWND uri_edit_ = nullptr;
  HWND copy_button_ = nullptr;
  HWND paste_join_button_ = nullptr;
  HWND relay_button_ = nullptr;
  HWND close_button_ = nullptr;
  HBITMAP qr_bitmap_ = nullptr;
  std::string active_uri_;
  bool lan_pending_ = false;
  int64_t expires_at_ = 0;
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
        Text(english_,
             L"Paste the link from the owner device (rimeflow://pair?... or "
             L"rimeflow://lan-pair?...):",
             L"粘贴发起方生成的配对链接（rimeflow://pair?... 或 rimeflow://lan-pair?...）："),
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
    copy_join_button_ = CreateControl(
        hwnd_, L"BUTTON", Text(english_, L"Copy join link", L"复制加入链接"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 200, 219, 130, 18, kCopyJoinButton);
    finish_button_ = CreateControl(
        hwnd_, L"BUTTON",
        Text(english_, L"Finish pairing", L"完成配对"),
        BS_PUSHBUTTON | WS_TABSTOP, 0, 340, 219, 170, 18, kFinishButton);
    ShowWindow(copy_join_button_, SW_HIDE);
    ShowWindow(finish_button_, SW_HIDE);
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
      return;
    }
    if (id == kCopyJoinButton && code == BN_CLICKED) {
      OnCopyJoinLink();
      return;
    }
    if (id == kFinishButton && code == BN_CLICKED) {
      OnFinishLanJoin();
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
    EnableWindow(name_edit_, !busy && !confirmed_ && !waiting_ && !lan_pending_);
    EnableWindow(submit_button_, !busy && !confirmed_ && !waiting_ && !lan_pending_);
    EnableWindow(check_button_, !busy && waiting_ && !confirmed_);
    EnableWindow(copy_join_button_, !busy && !confirmed_ && !lan_join_uri_.empty());
    EnableWindow(finish_button_, !busy && !confirmed_ && lan_pending_);
    EnableWindow(close_button_, !busy);
    const bool show_lan = !lan_join_uri_.empty();
    ShowWindow(copy_join_button_, show_lan ? SW_SHOW : SW_HIDE);
    ShowWindow(finish_button_, show_lan ? SW_SHOW : SW_HIDE);
    ShowWindow(check_button_, show_lan ? SW_HIDE : SW_SHOW);
  }

  void OnSubmit() {
    if (runner_.IsBusy() || waiting_ || confirmed_) {
      return;
    }
    const std::string uri = TrimWhitespace(WindowTextUtf8(uri_edit_));
    if (uri.empty()) {
      SetStatus(Text(english_,
                     L"Paste a rimeflow://pair? or rimeflow://lan-pair? link "
                     L"first.",
                     L"请先粘贴 rimeflow://pair?... 或 rimeflow://lan-pair?... 配对链接。"));
      return;
    }
    std::string display_name = WindowTextUtf8(name_edit_);
    if (display_name.empty()) {
      display_name = SyncService::DefaultDisplayName();
    }
    if (uri.rfind("rimeflow://lan-pair?", 0) == 0) {
      SubmitLanInvite(uri, display_name);
      return;
    }
    if (uri.rfind("rimeflow://lan-pair-confirm?", 0) == 0) {
      OnFinishLanJoin();
      return;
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

  void SubmitLanInvite(const std::string& invite_uri,
                       const std::string& display_name) {
    auto result = std::make_shared<LanJoinResult>();
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Generating join link…",
                   L"正在生成加入链接…"));
    runner_.Start(
        [service, invite_uri, display_name, result, error] {
          if (!service->AcceptLanInvite(invite_uri, display_name, *result,
                                        *error)) {
            *error = error->empty() ? "accept_lan_invite_failed" : *error;
          }
        },
        [this, result, error] {
          if (!error->empty()) {
            SetStatus(DescribeError(*error, english_));
            UpdateControls();
            return;
          }
          lan_join_uri_ = result->join_uri;
          lan_pending_ = true;
          SetText(uri_edit_, lan_join_uri_);
          SetText(own_key_edit_, result->public_key);
          SetStatus(Text(
              english_,
              L"Join link generated (shown above). Send it to the owner "
              L"device for public-key verification. After the owner approves, "
              L"paste the rimeflow://lan-pair-confirm?data=... link above and "
              L"click \"Finish pairing\".",
              L"加入链接已生成（见上方输入框）。请把它发给群主核对公钥；群主确认后会"
              L"把 rimeflow://lan-pair-confirm?data=... 确认链接发回，粘贴到上方输入框"
              L"后点击「完成配对」。"));
          UpdateControls();
        });
    UpdateControls();
  }

  void OnCopyJoinLink() {
    if (lan_join_uri_.empty()) {
      return;
    }
    if (service_.CopyTextToClipboardLocalOnly(lan_join_uri_)) {
      SetStatus(Text(english_,
                     L"Join link copied locally. Send it to the owner device.",
                     L"加入链接已复制到本机剪贴板，请发给群主设备核对公钥。"));
    } else {
      SetStatus(Text(english_, L"Failed to copy the join link.",
                     L"复制加入链接失败。"));
    }
  }

  void OnFinishLanJoin() {
    if (runner_.IsBusy() || confirmed_) {
      return;
    }
    const std::string confirm_uri = TrimWhitespace(WindowTextUtf8(uri_edit_));
    if (confirm_uri.rfind("rimeflow://lan-pair-confirm?", 0) != 0) {
      SetStatus(Text(
          english_,
          L"Paste the rimeflow://lan-pair-confirm?data=... link from the "
          L"owner device first.",
          L"请先粘贴群主设备返回的 rimeflow://lan-pair-confirm?data=... 确认链接。"));
      return;
    }
    auto error = std::make_shared<std::string>();
    SyncService* service = &service_;
    SetStatus(Text(english_, L"Finishing pairing…", L"正在完成配对…"));
    runner_.Start(
        [service, confirm_uri, error] {
          if (!service->FinishLanJoin(confirm_uri, *error)) {
            *error = error->empty() ? "finish_lan_join_failed" : *error;
          }
        },
        [this, error] {
          if (!error->empty()) {
            if (*error == "not_configured") {
              SetStatus(Text(
                  english_,
                  L"Generate a join link from the owner's invite link first, "
                  L"then paste the confirmation link.",
                  L"请先粘贴发起方的邀请链接生成加入链接，再粘贴确认链接完成配对。"));
            } else {
              SetStatus(DescribeError(*error, english_));
            }
            UpdateControls();
            return;
          }
          confirmed_ = true;
          lan_pending_ = false;
          KillTimer(hwnd_, kPollTimerId);
          std::vector<PeerInfo> peers;
          std::string ignore;
          const size_t count =
              service_.GetDevices(peers, ignore) ? peers.size() : 0;
          std::wstring message = Text(
              english_,
              L"Pairing confirmed. Clipboard sync is off by default; enable "
              L"it in settings.",
              L"配对成功。剪贴板同步默认关闭，请在设置中手动开启。");
          if (count > 0) {
            message += L" (";
            message += std::to_wstring(count);
            message += Text(english_, L" devices)", L" 台设备)");
          }
          SetStatus(message);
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
    kCopyJoinButton = 2107,
    kFinishButton = 2108,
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
  HWND copy_join_button_ = nullptr;
  HWND finish_button_ = nullptr;
  HWND close_button_ = nullptr;
  JoinSessionInfo session_;
  std::string lan_join_uri_;
  bool lan_pending_ = false;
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
  const auto status = service.GetStatus();
  if (status.server_url.empty()) {
    LanOwnerDialog lan_dialog(service);
    if (lan_dialog.DoModal(parent) == IDRETRY) {
      InviteDialog relay_dialog(service);
      relay_dialog.DoModal(parent);
    }
    return;
  }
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
