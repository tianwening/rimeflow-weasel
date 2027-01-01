#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSettingsInternal.h"

#include <RimeFlowSyncDialogs.h>

#include <algorithm>
#include <ctime>
#include <cwctype>
#include <string>
#include <thread>
#include <vector>

#include <WeaselUtility.h>

namespace rimeflow {
namespace settings {

namespace {

std::wstring LowercaseWide(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return value;
}

std::wstring FormatHistoryTime(int64_t unix_ms) {
  if (unix_ms <= 0) {
    return {};
  }
  const std::time_t stamp = static_cast<std::time_t>(unix_ms / 1000);
  std::tm local = {};
#if defined(_MSC_VER)
  localtime_s(&local, &stamp);
#else
  std::tm* converted = std::localtime(&stamp);
  if (converted) {
    local = *converted;
  }
#endif
  const std::time_t now = std::time(nullptr);
  std::tm now_local = {};
#if defined(_MSC_VER)
  localtime_s(&now_local, &now);
#else
  std::tm* converted_now = std::localtime(&now);
  if (converted_now) {
    now_local = *converted_now;
  }
#endif
  char buffer[64] = {};
  if (local.tm_year == now_local.tm_year &&
      local.tm_yday == now_local.tm_yday) {
    std::strftime(buffer, sizeof(buffer), "%H:%M", &local);
  } else if (local.tm_year == now_local.tm_year) {
    std::strftime(buffer, sizeof(buffer), "%m-%d %H:%M", &local);
  } else {
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M", &local);
  }
  return ui::Widen(buffer);
}

std::wstring HistoryPreview(const std::string& text) {
  std::wstring preview = ui::Widen(text);
  for (auto& ch : preview) {
    if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
      ch = L' ';
    }
  }
  if (preview.size() > 500) {
    preview.resize(500);
    preview += L"…";
  }
  return preview;
}

std::wstring SenderName(const sync::ClipboardHistoryEntry& entry) {
  if (!entry.sender_display_name.empty()) {
    return ui::Widen(entry.sender_display_name);
  }
  if (!entry.sender_device_id.empty()) {
    const std::wstring id = ui::Widen(entry.sender_device_id);
    return id.size() > 12 ? id.substr(0, 12) + L"…" : id;
  }
  return L"未知设备";
}

struct HistoryRow {
  size_t index = 0;
  const sync::ClipboardHistoryEntry* entry = nullptr;
};

std::vector<HistoryRow> FilterHistory(
    const std::vector<sync::ClipboardHistoryEntry>& history,
    const std::wstring& query) {
  std::vector<HistoryRow> rows;
  const std::wstring lowered = LowercaseWide(query);
  for (size_t index = 0; index < history.size(); ++index) {
    const auto& entry = history[index];
    if (!lowered.empty()) {
      const std::wstring text = LowercaseWide(ui::Widen(entry.text));
      const std::wstring sender =
          LowercaseWide(ui::Widen(entry.sender_display_name));
      if (text.find(lowered) == std::wstring::npos &&
          sender.find(lowered) == std::wstring::npos) {
        continue;
      }
    }
    rows.push_back({index, &entry});
  }
  return rows;
}

bool SamePeers(const std::vector<sync::PeerInfo>& left,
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

bool SameHistory(const std::vector<sync::ClipboardHistoryEntry>& left,
                 const std::vector<sync::ClipboardHistoryEntry>& right) {
  if (left.size() != right.size()) {
    return false;
  }
  if (left.empty()) {
    return true;
  }
  return left.front().message_id == right.front().message_id &&
         left.front().text == right.front().text &&
         left.back().message_id == right.back().message_id &&
         left.back().text == right.back().text;
}

void DrawClipboardControls(SettingsWindowImpl* owner,
                           int x,
                           int width,
                           int y) {
  const ui::UiColors colors = owner->Colors();
  const bool core_ready =
      owner->sync_service_ && owner->last_sync_status_.core_loaded;
  const bool sync_on = owner->last_sync_status_.sync_clipboard;
  owner->Round({x, y, x + width, y + 114}, 12, colors.card, colors.hairline,
               1);
  owner->AddToggle(
      "clip:sync", owner->Tr(L"Clipboard sync", L"剪贴板同步"),
      owner->Tr(L"Sync text between paired devices.",
                L"在已配对的设备间同步文本。"),
      {x + 4, y + 2, x + width - 4, y + 56}, sync_on, !core_ready);
  owner->AddToggle(
      "clip:autowrite", owner->Tr(L"Auto-write local clipboard",
                                  L"自动写入本机剪贴板"),
      sync_on ? owner->Tr(
                    L"Off by default; remote text may replace your clipboard.",
                    L"默认关闭；开启后远端内容可能直接覆盖本机剪贴板。")
              : owner->Tr(
                    L"Clipboard sync is off, so auto-write is unavailable.",
                    L"剪贴板同步已停用，因此自动写入当前不可操作。"),
      {x + 4, y + 58, x + width - 4, y + 112},
      owner->last_sync_status_.auto_write, !core_ready || !sync_on);
}

std::wstring ConnectionErrorText(const SettingsWindowImpl* owner) {
  if (!owner->sync_service_) {
    return owner->Tr(L"Sync service unavailable", L"同步服务不可用");
  }
  if (!owner->last_sync_status_.core_loaded) {
    const std::string& error = owner->last_sync_status_.last_error;
    return error.empty() ? owner->Tr(L"Sync core is not installed",
                                     L"同步核心未安装")
                         : ui::Widen(error);
  }
  if (owner->last_sync_status_.fatal_auth_error) {
    return owner->Tr(
        L"This device is no longer authorized and may have been revoked.",
        L"本机认证已失效，设备可能已在其他端被撤销。");
  }
  if (!owner->last_sync_status_.last_error.empty()) {
    return ui::Widen(owner->last_sync_status_.last_error);
  }
  return {};
}

std::wstring SyncSummaryText(const SettingsWindowImpl* owner) {
  if (!owner->sync_service_) {
    return owner->Tr(L"Sync unavailable", L"同步服务不可用");
  }
  if (!owner->last_sync_status_.core_loaded) {
    return owner->Tr(L"Sync core missing", L"同步核心未就绪");
  }
  if (owner->last_sync_status_.fatal_auth_error) {
    return owner->Tr(L"Device unauthorized", L"设备未授权");
  }
  if (owner->last_sync_status_.device_id.empty()) {
    return owner->Tr(L"Not paired", L"尚未配对设备");
  }
  if (!owner->last_sync_status_.sync_clipboard) {
    return owner->Tr(L"Clipboard sync is off", L"剪贴板同步已关闭");
  }
  if (owner->last_sync_status_.direct_peer_count > 0) {
    return std::to_wstring(owner->last_sync_status_.direct_peer_count) +
           owner->Tr(L" devices · LAN direct", L" 台设备 · 局域网直连");
  }
  const bool relay_configured = !owner->last_sync_status_.server_url.empty();
  if (relay_configured && owner->last_sync_status_.phase == "ready") {
    return std::to_wstring(owner->last_sync_status_.peer_count) +
           owner->Tr(L" devices · self-hosted relay",
                     L" 台设备 · 已通过自建中继");
  }
  if (!relay_configured) {
    return owner->Tr(L"Waiting for devices on the same Wi-Fi",
                     L"等待同一 Wi-Fi 下的设备");
  }
  return owner->Tr(L"Waiting for LAN or self-hosted relay…",
                   L"等待局域网直连或自建中继…");
}

}  // namespace

bool SettingsWindowImpl::RefreshClipboardSnapshot() {
  if (!sync_service_) {
    last_sync_status_ = {};
    history_.clear();
    peers_.clear();
    return false;
  }
  last_sync_status_ = sync_service_->GetStatus();
  history_ = sync_service_->GetClipboardHistory();
  std::string error;
  std::vector<sync::PeerInfo> peers;
  if (sync_service_->GetDevices(peers, error)) {
    peers_ = std::move(peers);
    const std::string& self_id = last_sync_status_.device_id;
    if (!self_id.empty() &&
        std::find_if(peers_.begin(), peers_.end(), [&](const sync::PeerInfo& p) {
          return p.device_id == self_id;
        }) == peers_.end()) {
      sync::PeerInfo self;
      self.device_id = self_id;
      self.platform = "Windows";
      self.status = "active";
      peers_.insert(peers_.begin(), std::move(self));
    }
  }
  return true;
}

bool SettingsWindowImpl::EnsureClipboard(bool reload) {
  if (!clipboard_initialized_ || reload) {
    clipboard_initialized_ = true;
    clipboard_status_.clear();
    clipboard_status_error_ = false;
    device_status_.clear();
    device_status_error_ = false;
  }
  return RefreshClipboardSnapshot();
}

void SettingsWindowImpl::ToggleClipboardSync() {
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    clipboard_status_ = "同步核心未就绪，无法修改剪贴板同步";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  const bool next = !last_sync_status_.sync_clipboard;
  if (!sync_service_->SetSyncClipboard(next)) {
    std::string error = sync_service_->GetStatus().last_error;
    clipboard_status_ =
        "更新剪贴板同步失败" + (error.empty() ? std::string() : "：" + error);
    clipboard_status_error_ = true;
  } else {
    clipboard_status_ = next ? "已启用剪贴板同步" : "已停用剪贴板同步";
    clipboard_status_error_ = false;
  }
  RefreshClipboardSnapshot();
  RefreshSyncStatus();
  Relayout();
}

void SettingsWindowImpl::ToggleClipboardAutoWrite() {
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    clipboard_status_ = "同步核心未就绪，无法修改自动写入";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  if (!last_sync_status_.sync_clipboard) {
    clipboard_status_ = "请先启用剪贴板同步";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  const bool next = !last_sync_status_.auto_write;
  if (!sync_service_->SetAutoWrite(next)) {
    std::string error = sync_service_->GetStatus().last_error;
    clipboard_status_ =
        "更新自动写入失败" + (error.empty() ? std::string() : "：" + error);
    clipboard_status_error_ = true;
  } else {
    clipboard_status_ = next ? "已开启自动写入本机剪贴板"
                             : "已关闭自动写入本机剪贴板";
    clipboard_status_error_ = false;
  }
  RefreshClipboardSnapshot();
  RefreshSyncStatus();
  Relayout();
}

void SettingsWindowImpl::ReconnectClipboard() {
  if (!sync_service_) {
    clipboard_status_ = "同步服务不可用";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  if (!last_sync_status_.sync_clipboard) {
    clipboard_status_ = "请先启用剪贴板同步";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  sync_service_->TriggerReconnect();
  clipboard_status_ = "正在重新连接同步服务…";
  clipboard_status_error_ = false;
  RefreshClipboardSnapshot();
  Relayout();
}

void SettingsWindowImpl::CopyHistoryEntry(size_t index) {
  if (!sync_service_ || index >= history_.size()) {
    clipboard_status_ = "该剪贴板记录已不存在";
    clipboard_status_error_ = true;
    Relayout();
    return;
  }
  if (!sync_service_->CopyHistoryEntryToClipboard(history_[index])) {
    clipboard_status_ = "复制到剪贴板失败";
    clipboard_status_error_ = true;
  } else {
    clipboard_status_ = "已复制到剪贴板";
    clipboard_status_error_ = false;
  }
  Relayout();
}

void SettingsWindowImpl::ShowInviteDialog() {
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    device_status_ = "同步核心未就绪，无法添加设备";
    device_status_error_ = true;
    Relayout();
    return;
  }
  RimeFlowSyncUi::ShowInviteDialog(*sync_service_, hwnd_);
  RefreshClipboardSnapshot();
  device_status_.clear();
  device_status_error_ = false;
  if (!last_sync_status_.device_id.empty() && !device_refreshing_) {
    RefreshDevicesAsync();
  } else {
    Relayout();
  }
}

void SettingsWindowImpl::ShowJoinDialog() {
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    device_status_ = "同步核心未就绪，无法通过链接加入";
    device_status_error_ = true;
    Relayout();
    return;
  }
  RimeFlowSyncUi::ShowJoinDialog(*sync_service_, hwnd_);
  RefreshClipboardSnapshot();
  device_status_.clear();
  device_status_error_ = false;
  if (!last_sync_status_.device_id.empty() && !device_refreshing_) {
    RefreshDevicesAsync();
  } else {
    Relayout();
  }
}

void SettingsWindowImpl::RefreshDevicesAsync() {
  if (device_refreshing_ || device_reset_busy_) {
    return;
  }
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    device_status_ = "同步核心未就绪，无法刷新设备";
    device_status_error_ = true;
    Relayout();
    return;
  }
  if (last_sync_status_.device_id.empty()) {
    device_status_ = "尚未加入设备组";
    device_status_error_ = false;
    Relayout();
    return;
  }
  device_refreshing_ = true;
  device_status_ = "正在刷新设备列表…";
  device_status_error_ = false;
  Relayout();

  sync::SyncService* service = sync_service_;
  SettingsWindowImpl* self = this;
  auto* result = new DeviceRefreshResult();
  BeginBackgroundOperation();
  try {
    std::thread([self, service, result]() {
      std::string error;
      result->ok = service->RefreshDevices(error);
      if (result->ok) {
        service->GetDevices(result->peers, error);
      } else {
        result->error = error.empty() ? "刷新设备列表失败" : error;
      }
      if (!PostSettingsAsyncResult(2, result)) {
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

void SettingsWindowImpl::RevokeDevice(const std::string& device_id,
                                      const std::wstring& display_name) {
  if (device_id.empty() || device_refreshing_ || device_reset_busy_) {
    return;
  }
  if (!last_sync_status_.device_id.empty() &&
      device_id == last_sync_status_.device_id) {
    device_status_ = "不能撤销本机设备";
    device_status_error_ = true;
    Relayout();
    return;
  }
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    device_status_ = "同步核心未就绪，无法撤销设备";
    device_status_error_ = true;
    Relayout();
    return;
  }
  const std::wstring name =
      display_name.empty() ? ui::Widen(device_id) : display_name;
  const std::wstring prompt =
      L"撤销设备“" + name +
      L"”？\r\n撤销后该设备将立即断开连接，无法再接收或发送剪贴板同步内容。\r\n"
      L"本机设备不能在此撤销。";
  if (MessageBoxW(hwnd_, prompt.c_str(), L"撤销配对",
                  MB_OKCANCEL | MB_ICONWARNING) != IDOK) {
    return;
  }
  device_refreshing_ = true;
  device_status_ = "正在撤销设备…";
  device_status_error_ = false;
  Relayout();

  sync::SyncService* service = sync_service_;
  SettingsWindowImpl* self = this;
  auto* result = new DeviceRefreshResult();
  BeginBackgroundOperation();
  try {
    std::thread([self, service, device_id, result]() {
      std::string error;
      result->ok = service->RevokeDevice(device_id, error);
      if (result->ok) {
        service->GetDevices(result->peers, error);
      } else {
        result->error = error.empty() ? "撤销设备失败" : error;
      }
      if (!PostSettingsAsyncResult(2, result)) {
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

void SettingsWindowImpl::HandleDeviceRefresh(
    std::unique_ptr<DeviceRefreshResult> result) {
  device_refreshing_ = false;
  if (!result->ok) {
    device_status_ =
        result->error.empty() ? "刷新设备列表失败" : result->error;
    device_status_error_ = true;
  } else {
    peers_ = result->peers;
    const std::string& self_id = last_sync_status_.device_id;
    if (!self_id.empty() &&
        std::find_if(peers_.begin(), peers_.end(), [&](const sync::PeerInfo& p) {
          return p.device_id == self_id;
        }) == peers_.end()) {
      sync::PeerInfo self;
      self.device_id = self_id;
      self.platform = "Windows";
      self.status = "active";
      peers_.insert(peers_.begin(), std::move(self));
    }
    device_status_ = "设备列表已刷新";
    device_status_error_ = false;
  }
  RefreshClipboardSnapshot();
  Relayout();
}

void SettingsWindowImpl::ConfirmResetPairing() {
  if (device_reset_busy_ || device_refreshing_) {
    return;
  }
  if (!sync_service_ || !sync_service_->IsCoreLoaded()) {
    device_status_ = "同步核心未就绪，无法重置配对状态";
    device_status_error_ = true;
    Relayout();
    return;
  }
  if (last_sync_status_.device_id.empty()) {
    device_status_ = "本机尚未加入设备组，无需重置";
    device_status_error_ = false;
    Relayout();
    return;
  }
  const std::wstring prompt =
      L"重置本地配对状态？\r\n"
      L"将清除本机保存的同步身份与令牌，并重新生成本机身份。\r\n"
      L"不会修改 Rime 配置、个人词库、用户词库同步或坚果云合并数据。";
  if (MessageBoxW(hwnd_, prompt.c_str(), L"重置本地配对状态",
                  MB_OKCANCEL | MB_ICONWARNING) != IDOK) {
    return;
  }
  ResetPairingAsync();
}

void SettingsWindowImpl::ResetPairingAsync() {
  if (!sync_service_ || device_reset_busy_) {
    return;
  }
  device_reset_busy_ = true;
  device_status_ = "正在重置本地配对状态…";
  device_status_error_ = false;
  Relayout();

  sync::SyncService* service = sync_service_;
  SettingsWindowImpl* self = this;
  auto* result = new ResetPairingResult();
  BeginBackgroundOperation();
  try {
    std::thread([self, service, result]() {
      std::string error;
      result->ok = service->ResetLocalState(error);
      result->error = error;
      if (!PostSettingsAsyncResult(3, result)) {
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

void SettingsWindowImpl::HandleResetPairing(
    std::unique_ptr<ResetPairingResult> result) {
  device_reset_busy_ = false;
  if (!result->ok) {
    device_status_ =
        result->error.empty() ? "重置本地配对状态失败" : result->error;
    device_status_error_ = true;
  } else {
    device_status_ = "本地配对状态已重置，可重新添加或加入设备";
    device_status_error_ = false;
  }
  RefreshClipboardSnapshot();
  RefreshSyncStatus();
  Relayout();
}

void SettingsWindowImpl::BuildClipboardPage(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const int logical_client_width = x + width + 32;

  AddButton("clip:tab:history", Tr(L"History", L"历史记录"),
            {logical_client_width - 218, 22, logical_client_width - 124, 52},
            WidgetStyle::SegmentFirst, Tr(L"History", L"历史记录"), {}, true,
            false, {}, true);
  AddButton("clip:tab:devices", Tr(L"Devices", L"设备管理"),
            {logical_client_width - 122, 22, logical_client_width - 32, 52},
            WidgetStyle::SegmentLast, Tr(L"Devices", L"设备管理"), {}, false,
            false, {}, true);

  DrawClipboardControls(this, x, width, y);
  y += 114 + 16;

  const std::wstring error = ConnectionErrorText(this);
  if (!error.empty()) {
    Round({x, y, x + width, y + 40}, 9, colors.card, colors.destructive, 1);
    Label(error, {x + 14, y + 4, x + width - 14, y + 36}, 11,
          colors.destructive,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += 48;
  }

  Label(Tr(L"Recently received", L"最近收到"), {x, y, x + width - 300, y + 30},
        13, colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  AddEdit("clip.search", Tr(L"Search content or device", L"搜索内容或设备"),
          clip_search_, {x + width - 268, y, x + width, y + 32}, {}, false,
          false, false);
  y += 42;

  const std::vector<HistoryRow> rows = FilterHistory(history_, clip_search_);
  if (rows.empty()) {
    const int empty_h = 150;
    Round({x, y, x + width, y + empty_h}, 12, colors.card, colors.hairline, 1);
    Label(history_.empty() ? Tr(L"No clipboard history yet",
                                L"暂无远端剪贴板记录")
                           : Tr(L"No matching clipboard entries",
                                L"没有匹配的剪贴板记录"),
          {x + 20, y + 46, x + width - 20, y + 74}, 13, colors.text,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    Label(last_sync_status_.device_id.empty()
              ? Tr(L"Join a device group and enable clipboard sync to see remote entries here.",
                   L"加入设备组并启用剪贴板同步后，远端记录会显示在这里。")
              : Tr(L"Synced content appears here and is never written to logs.",
                   L"已同步的内容会显示在这里；本页不会写入日志。"),
          {x + 20, y + 78, x + width - 20, y + 108}, 11, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += empty_h + 12;
    return;
  }

  const int row_h = 72;
  const int list_h = static_cast<int>(rows.size()) * row_h;
  Round({x, y, x + width, y + list_h + 4}, 12, colors.card, colors.hairline, 1);
  for (size_t row_index = 0; row_index < rows.size(); ++row_index) {
    const HistoryRow& row = rows[row_index];
    const int ry = y + 2 + static_cast<int>(row_index) * row_h;
    Label(SenderName(*row.entry),
          {x + 16, ry + 8, x + width - 188, ry + 28}, 12, colors.text,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, FW_SEMIBOLD);
    Label(FormatHistoryTime(row.entry->copied_at_unix_ms),
          {x + width - 184, ry + 8, x + width - 88, ry + 28}, 11,
          colors.secondary, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    Label(HistoryPreview(row.entry->text),
          {x + 16, ry + 30, x + width - 88, ry + 62}, 11, colors.secondary,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    AddButton("clip:copy:" + std::to_string(row.index),
              Tr(L"Copy this clipboard entry", L"复制这条剪贴板内容"),
              {x + width - 78, ry + 21, x + width - 16, ry + 51},
              WidgetStyle::Ghost, Tr(L"Copy", L"复制"));
    if (row_index + 1 < rows.size()) {
      Line(x + 16, x + width - 16, ry + row_h - 1, colors.hairline);
    }
  }
  y += list_h + 10;
}

void SettingsWindowImpl::BuildDevicesPage(int x, int width, int& y) {
  const ui::UiColors colors = Colors();
  const int logical_client_width = x + width + 32;
  const bool english = English();
  const bool core_ready =
      sync_service_ && last_sync_status_.core_loaded;
  const bool configured = core_ready && !last_sync_status_.device_id.empty();
  const bool busy = device_refreshing_ || device_reset_busy_;

  AddButton("clip:tab:history", Tr(L"History", L"历史记录"),
            {logical_client_width - 218, 22, logical_client_width - 124, 52},
            WidgetStyle::SegmentFirst, Tr(L"History", L"历史记录"), {}, false,
            false, {}, true);
  AddButton("clip:tab:devices", Tr(L"Devices", L"设备管理"),
            {logical_client_width - 122, 22, logical_client_width - 32, 52},
            WidgetStyle::SegmentLast, Tr(L"Devices", L"设备管理"), {}, true,
            false, {}, true);

  DrawClipboardControls(this, x, width, y);
  y += 114 + 14;

  const std::wstring error = ConnectionErrorText(this);
  if (!error.empty()) {
    Round({x, y, x + width, y + 40}, 9, colors.card, colors.destructive, 1);
    Label(error, {x + 14, y + 4, x + width - 14, y + 36}, 11,
          colors.destructive,
          DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += 48;
  }

  Label(Tr(L"Paired devices", L"配对设备"), {x, y, x + 220, y + 30}, 13,
        colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
  int right = x + width;
  AddButton("dev:refresh", Tr(L"Refresh devices", L"刷新设备"),
            {right - 62, y + 1, right, y + 29}, WidgetStyle::Link,
            Tr(L"Refresh", L"刷新"), {}, false, !configured || busy);
  right -= 70;
  AddButton("dev:join", Tr(L"Join with pairing link", L"通过链接加入"),
            {right - 104, y + 1, right, y + 29}, WidgetStyle::Link,
            Tr(L"Join with link", L"通过链接加入"), {}, false, !core_ready);
  right -= 112;
  AddButton("dev:add", Tr(L"Add a device", L"添加设备"),
            {right - 94, y + 1, right, y + 29}, WidgetStyle::Link,
            Tr(L"+ Add device", L"＋ 添加设备"), {}, false, !core_ready);
  y += 38;

  if (peers_.empty()) {
    const int empty_h = 150;
    Round({x, y, x + width, y + empty_h}, 12, colors.card, colors.hairline, 1);
    Label(core_ready ? Tr(L"Not in a device group yet",
                          L"尚未加入设备组")
                     : Tr(L"Sync core is not ready", L"同步核心未就绪"),
          {x + 20, y + 44, x + width - 20, y + 72}, 13, colors.text,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE, FW_SEMIBOLD);
    Label(core_ready
              ? Tr(L"Add the first device or join with a pairing link to manage members here.",
                   L"添加第一台设备或通过配对链接加入后，即可在此管理成员。")
              : Tr(L"Make sure the bundled sync core is present, then reopen settings.",
                   L"请确认随包同步核心存在，然后重新打开设置。"),
          {x + 20, y + 78, x + width - 20, y + 108}, 11, colors.secondary,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += empty_h + 14;
  } else {
    const int row_h = 78;
    const int list_h = static_cast<int>(peers_.size()) * row_h;
    Round({x, y, x + width, y + list_h + 4}, 12, colors.card, colors.hairline,
          1);
    for (size_t index = 0; index < peers_.size(); ++index) {
      const sync::PeerInfo& peer = peers_[index];
      const int ry = y + 2 + static_cast<int>(index) * row_h;
      const bool is_self = !last_sync_status_.device_id.empty() &&
                           peer.device_id == last_sync_status_.device_id;
      const std::wstring id = ui::Widen(peer.device_id);
      std::wstring name =
          ui::Widen(peer.display_name);
      if (name.empty()) {
        name = is_self ? Tr(L"This computer", L"本机")
                       : (id.size() > 16 ? id.substr(0, 16) + L"…" : id);
      }
      Round({x + 14, ry + 20, x + 42, ry + 48}, 8, colors.selected_fill,
            colors.hairline, 1);
      Label(is_self ? L"PC" : L"•", {x + 14, ry + 20, x + 42, ry + 48}, 10,
            colors.accent, DT_CENTER | DT_VCENTER | DT_SINGLELINE,
            FW_SEMIBOLD);
      Label(name, {x + 54, ry + 10, x + width - 138, ry + 30}, 13,
            colors.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
            FW_SEMIBOLD);
      std::wstring badges;
      if (is_self) {
        badges += Tr(L"This computer", L"本机");
        badges += L" · ";
      }
      badges += peer.platform.empty() ? L"Windows" : ui::Widen(peer.platform);
      if (peer.status != "active") {
        badges += Tr(L" · revoked", L" · 已撤销");
      }
      Label(badges, {x + 54, ry + 31, x + width - 138, ry + 49}, 11,
            is_self ? colors.accent : colors.secondary,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      Label(Tr(L"Device ID: ", L"设备 ID：") + id,
            {x + 54, ry + 50, x + width - 138, ry + 68}, 10,
            colors.secondary,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      if (is_self) {
        Label(Tr(L"Protected", L"本机 · 受保护"),
              {x + width - 136, ry + 26, x + width - 16, ry + 52}, 11,
              colors.secondary,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
      } else if (peer.status == "active") {
        AddButton("dev:revoke:" + peer.device_id,
                  Tr(L"Revoke pairing", L"撤销配对"),
                  {x + width - 112, ry + 24, x + width - 16, ry + 54},
                  WidgetStyle::Link, Tr(L"Revoke pairing", L"撤销配对"), {},
                  false, busy || !core_ready ||
                             last_sync_status_.server_url.empty());
      } else {
        Label(Tr(L"Revoked", L"已撤销"),
              {x + width - 104, ry + 26, x + width - 16, ry + 52}, 11,
              colors.secondary,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
      }
      if (index + 1 < peers_.size()) {
        Line(x + 16, x + width - 16, ry + row_h - 1, colors.hairline);
      }
    }
    y += list_h + 16;
  }

  AddButton("dev:reset", Tr(L"Reset local pairing state…",
                            L"重置本地配对状态…"),
            {x, y, x + 196, y + 34}, WidgetStyle::Ghost,
            Tr(L"Reset local pairing…", L"重置本地配对状态…"), {}, false,
            !configured || busy);
  Label(Tr(L"Only removes this computer's saved sync identity and tokens. Rime configuration, dictionaries, user dictionary sync and Nutstore data are untouched.",
           L"仅清除本机保存的同步身份与令牌；不会修改 Rime 配置、个人词库、用户词库同步或坚果云数据。"),
        {x + 210, y, x + width, y + 40}, 11, colors.secondary,
        DT_LEFT | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
  y += 48;
  (void)english;
}

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
