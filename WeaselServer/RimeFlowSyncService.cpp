#include "stdafx.h"

#ifdef RIMEFLOW_BUILD

#include "RimeFlowSyncService.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace rimeflow {
namespace sync {

namespace {

constexpr size_t kMaxHistoryEntries = 20;
constexpr uint32_t kPendingFetchLimit = 100;

std::string UrlEncode(const std::string& input) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(input.size() * 2);
  for (unsigned char ch : input) {
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
        (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' ||
        ch == '~') {
      out.push_back(static_cast<char>(ch));
    } else {
      out.push_back('%');
      out.push_back(kHex[(ch >> 4) & 0x0F]);
      out.push_back(kHex[ch & 0x0F]);
    }
  }
  return out;
}

int HexVal(char ch) {
  if (ch >= '0' && ch <= '9')
    return ch - '0';
  if (ch >= 'a' && ch <= 'f')
    return 10 + (ch - 'a');
  if (ch >= 'A' && ch <= 'F')
    return 10 + (ch - 'A');
  return -1;
}

std::string UrlDecode(const std::string& input) {
  std::string out;
  out.reserve(input.size());
  for (size_t idx = 0; idx < input.size(); ++idx) {
    if (input[idx] == '%' && idx + 2 < input.size()) {
      int hi = HexVal(input[idx + 1]);
      int lo = HexVal(input[idx + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        idx += 2;
        continue;
      }
    } else if (input[idx] == '+') {
      out.push_back(' ');
      continue;
    }
    out.push_back(input[idx]);
  }
  return out;
}

std::string Trim(const std::string& input) {
  size_t start = 0;
  while (start < input.size() &&
         (input[start] == ' ' || input[start] == '\t' || input[start] == '\r' ||
          input[start] == '\n')) {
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

}  // namespace

SyncService::SyncService() = default;

SyncService::~SyncService() {
  Stop();
}

void SyncService::SetLogCallback(LogCallback cb) {
  std::lock_guard<std::mutex> lock(callback_mutex_);
  log_cb_ = std::move(cb);
}

void SyncService::SetClipboardReceivedCallback(ClipboardReceivedCallback cb) {
  std::lock_guard<std::mutex> lock(callback_mutex_);
  clipboard_cb_ = std::move(cb);
}

void SyncService::Log(const std::string& message) {
  LogCallback cb;
  {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    cb = log_cb_;
  }
  if (cb) {
    cb(message);
  }
}

void SyncService::SetLastError(const std::string& error) {
  std::lock_guard<std::mutex> lock(error_mutex_);
  last_error_ = error;
}

int64_t SyncService::NowUnixMs() {
  auto now = std::chrono::system_clock::now().time_since_epoch();
  return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

std::string SyncService::DefaultDisplayName() {
  wchar_t host[MAX_COMPUTERNAME_LENGTH + 1] = {0};
  DWORD len = _countof(host);
  if (GetComputerNameW(host, &len) && len > 0) {
    return WideToUtf8(std::wstring(host, len));
  }
  return "Windows PC";
}

std::string SyncService::BuildPairUri(const std::string& server_url,
                                      const std::string& invite_id,
                                      const std::string& invite_secret,
                                      const std::string& invite_payload) {
  return "rimeflow://pair?invite_id=" + UrlEncode(invite_id) +
         "&invite_secret=" + UrlEncode(invite_secret) +
         "&invite_payload=" + UrlEncode(invite_payload) +
         "&server_url=" + UrlEncode(server_url);
}

bool SyncService::ParsePairUri(const std::string& uri,
                               std::string& server_url,
                               std::string& invite_id,
                               std::string& invite_secret,
                               std::string& invite_payload) {
  server_url.clear();
  invite_id.clear();
  invite_secret.clear();
  invite_payload.clear();

  std::string trimmed = Trim(uri);
  const std::string kPrefix = "rimeflow://pair?";
  if (trimmed.rfind(kPrefix, 0) != 0) {
    return false;
  }
  std::string query = trimmed.substr(kPrefix.size());
  size_t pos = 0;
  while (pos < query.size()) {
    size_t amp = query.find('&', pos);
    std::string pair = (amp == std::string::npos)
                           ? query.substr(pos)
                           : query.substr(pos, amp - pos);
    size_t eq = pair.find('=');
    if (eq != std::string::npos) {
      std::string key = UrlDecode(pair.substr(0, eq));
      std::string val = UrlDecode(pair.substr(eq + 1));
      if (key == "server_url") {
        server_url = val;
      } else if (key == "invite_id") {
        invite_id = val;
      } else if (key == "invite_secret") {
        invite_secret = val;
      } else if (key == "invite_payload") {
        invite_payload = val;
      }
    }
    if (amp == std::string::npos) {
      break;
    }
    pos = amp + 1;
  }
  return !server_url.empty() && !invite_id.empty() && !invite_secret.empty() &&
         !invite_payload.empty();
}

bool SyncService::Start(const std::filesystem::path& dll_path,
                        const std::filesystem::path& state_path,
                        bool enable_clipboard_listener) {
  Stop();
  SetLastError("");

  if (!core_.Load(dll_path)) {
    SetLastError(core_.last_error());
    Log("RimeFlow sync core unavailable: " + core_.last_error());
    return false;
  }

  store_ = std::make_unique<DpapiStateStore>(state_path);
  std::string saved_state;
  if (!store_->Load(saved_state)) {
    Log("RimeFlow DPAPI state could not be decrypted; starting unconfigured");
    saved_state.clear();
  }

  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    client_ = core_.client_new(saved_state.c_str());
    if (!client_) {
      Log("RimeFlow saved state invalid; falling back to empty state");
      client_ = core_.client_new("");
    }
  }
  if (!saved_state.empty()) {
    SecureZeroMemory(saved_state.data(), saved_state.size());
  }

  if (!client_) {
    SetLastError("failed_to_create_sync_client");
    return false;
  }
  last_sent_roster_json_.clear();

  running_.store(true);
  last_seen_clipboard_seq_.store(GetClipboardSequenceNumber());

  send_thread_ = std::thread(&SyncService::SendWorkerLoop, this);
  ws_thread_ = std::thread(&SyncService::WsWorkerLoop, this);
  direct_thread_ = std::thread(&SyncService::DirectWorkerLoop, this);
  if (enable_clipboard_listener) {
    clipboard_thread_ = std::thread(&SyncService::ClipboardThreadMain, this);
  }

  RequestOutboxFlush();
  Log("RimeFlow sync service started (core " + core_.core_version() + ")");
  return true;
}

void SyncService::Stop() {
  bool was_running = running_.exchange(false);
  if (was_running) {
    {
      std::lock_guard<std::mutex> lock(ws_cv_mutex_);
      ws_cv_.notify_all();
    }
    {
      std::lock_guard<std::mutex> lock(send_mutex_);
      send_cv_.notify_all();
    }
    {
      std::lock_guard<std::mutex> lock(active_ws_mutex_);
      if (active_ws_) {
        active_ws_->Close();
      }
    }
    HWND hwnd = clip_hwnd_.load();
    if (hwnd) {
      PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    if (ws_thread_.joinable()) {
      ws_thread_.join();
    }
    if (send_thread_.joinable()) {
      send_thread_.join();
    }
    if (direct_thread_.joinable()) {
      direct_thread_.join();
    }
    if (clipboard_thread_.joinable()) {
      clipboard_thread_.join();
    }
  }

  {
    StopDirect();
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (client_ && core_.IsLoaded()) {
      char* stop_raw = core_.client_stop(client_);
      if (stop_raw) {
        core_.free_string(stop_raw);
      }
      core_.client_free(client_);
    }
    client_ = nullptr;
  }
  {
    std::lock_guard<std::mutex> lock(send_mutex_);
    flush_requested_.store(false);
    while (!send_queue_.empty()) {
      SecureZeroMemory(send_queue_.front().data(),
                       send_queue_.front().size());
      send_queue_.pop_front();
    }
  }
  {
    std::lock_guard<std::mutex> lock(clip_write_mutex_);
    if (!pending_remote_write_.empty()) {
      SecureZeroMemory(pending_remote_write_.data(),
                       pending_remote_write_.size());
      pending_remote_write_.clear();
    }
  }
}

bool SyncService::ResetLocalState(std::string& error_out) {
  const std::filesystem::path state_path =
      store_ ? store_->path() : DpapiStateStore::DefaultStatePath();
  Stop();
  if (!DeleteFileW(state_path.c_str())) {
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
      error_out = code == ERROR_ACCESS_DENIED
                      ? "没有权限清除本地同步状态"
                      : "无法清除本地同步状态";
      Start();
      return false;
    }
  }
  if (!Start()) {
    error_out = GetStatus().last_error;
    if (error_out.empty()) {
      error_out = "同步服务重启失败";
    }
    return false;
  }
  error_out.clear();
  return true;
}

bool SyncService::IsCoreLoaded() const {
  return core_.IsLoaded();
}

SyncStatusSnapshot SyncService::GetStatus() {
  SyncStatusSnapshot snap;
  snap.core_loaded = core_.IsLoaded();
  {
    std::lock_guard<std::mutex> lock(error_mutex_);
    snap.last_error = last_error_;
  }
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    return snap;
  }
  json::Value parsed;
  std::string err;
  if (!core_.TakeJson(core_.client_status(client_), parsed, err)) {
    snap.last_error = err;
    return snap;
  }
  const json::Value* st = parsed.get("status");
  if (!st || !st->is_object()) {
    return snap;
  }
  snap.phase = st->get_string("phase", "stopped");
  snap.server_url = st->get_string("server_url");
  snap.device_id = st->get_string("device_id");
  snap.group_id = st->get_string("group_id");
  snap.peer_count = static_cast<size_t>(st->get_uint("peer_count", 0));
  snap.cursor = st->get_uint("cursor", 0);
  snap.group_epoch = st->get_uint("group_epoch", 1);
  snap.pending_outbox_count =
      static_cast<size_t>(st->get_uint("pending_outbox_count", 0));
  snap.fatal_auth_error = st->get_bool("fatal_auth_error", false);
  snap.sync_clipboard = st->get_bool("sync_clipboard", false);
  snap.auto_write = st->get_bool("auto_write", false);
  snap.is_owner = st->get_bool("is_owner", false);
  snap.has_roster = st->get_bool("has_roster", false);
  RefreshDirectStatusLocked();
  snap.direct_running = direct_running_;
  snap.direct_peer_count = direct_peer_count_;
  return snap;
}

bool SyncService::PersistStateLocked() {
  if (!client_ || !core_.IsLoaded() || !store_) {
    return false;
  }
  json::Value parsed;
  std::string err;
  if (!core_.TakeJson(core_.client_export_state(client_), parsed, err)) {
    return false;
  }
  const json::Value* state_val = parsed.get("state");
  if (!state_val || !state_val->is_object()) {
    return false;
  }
  std::string serialized = state_val->dump();
  bool ok = store_->Save(serialized);
  if (!serialized.empty()) {
    SecureZeroMemory(serialized.data(), serialized.size());
  }
  return ok;
}

bool SyncService::SetSyncClipboard(bool enabled) {
  bool persisted = false;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      return false;
    }
    json::Value parsed;
    std::string err;
    if (!core_.TakeJson(
            core_.client_set_options(client_, enabled ? 1 : 0, -1), parsed,
            err)) {
      SetLastError(err);
      return false;
    }
    persisted = PersistStateLocked();
  }
  if (enabled) {
    TriggerReconnect();
  } else {
    StopDirect();
    reconnect_requested_.store(true);
    {
      std::lock_guard<std::mutex> lock(active_ws_mutex_);
      if (active_ws_) {
        active_ws_->Close();
      }
    }
    {
      std::lock_guard<std::mutex> lock(send_mutex_);
      flush_requested_.store(false);
      while (!send_queue_.empty()) {
        SecureZeroMemory(send_queue_.front().data(),
                         send_queue_.front().size());
        send_queue_.pop_front();
      }
    }
    {
      std::lock_guard<std::mutex> lock(ws_cv_mutex_);
      ws_cv_.notify_all();
    }
  }
  return persisted;
}

bool SyncService::SetAutoWrite(bool enabled) {
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    return false;
  }
  json::Value parsed;
  std::string err;
  if (!core_.TakeJson(
          core_.client_set_options(client_, -1, enabled ? 1 : 0), parsed,
          err)) {
    SetLastError(err);
    return false;
  }
  return PersistStateLocked();
}

void SyncService::TriggerReconnect() {
  const SyncStatusSnapshot status = GetStatus();
  if (!status.core_loaded || !status.sync_clipboard ||
      status.fatal_auth_error) {
    return;
  }
  StopDirect();
  reconnect_requested_.store(true);
  {
    std::lock_guard<std::mutex> lock(active_ws_mutex_);
    if (active_ws_) {
      active_ws_->Close();
    }
  }
  std::lock_guard<std::mutex> lock(ws_cv_mutex_);
  ws_cv_.notify_all();
  std::lock_guard<std::mutex> send_lock(send_mutex_);
  flush_requested_.store(true);
  send_cv_.notify_one();
}

std::vector<ClipboardHistoryEntry> SyncService::GetClipboardHistory() {
  std::lock_guard<std::mutex> lock(history_mutex_);
  return std::vector<ClipboardHistoryEntry>(history_.begin(), history_.end());
}

bool SyncService::CopyHistoryItemToClipboard(size_t index) {
  ClipboardHistoryEntry entry;
  {
    std::lock_guard<std::mutex> lock(history_mutex_);
    if (index >= history_.size()) {
      return false;
    }
    entry = history_[index];
  }
  return CopyHistoryEntryToClipboard(entry);
}

bool SyncService::CopyHistoryEntryToClipboard(
    const ClipboardHistoryEntry& entry) {
  const std::string& text = entry.text;
  if (text.empty()) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (client_ && core_.IsLoaded()) {
      json::Value ignored;
      std::string err;
      core_.TakeJson(
          core_.client_record_remote_write(client_, text.c_str(), NowUnixMs()),
          ignored, err);
    }
  }
  PostRemoteClipboardWrite(text);
  return true;
}

bool SyncService::CopyTextToClipboardLocalOnly(const std::string& text) {
  if (text.empty()) {
    return false;
  }
  std::wstring wide = Utf8ToWide(text);
  if (wide.empty()) {
    return false;
  }
  bool opened = false;
  for (int attempt = 0; attempt < 5; ++attempt) {
    if (OpenClipboard(nullptr)) {
      opened = true;
      break;
    }
    Sleep(20);
  }
  if (!opened) {
    return false;
  }
  if (!EmptyClipboard()) {
    CloseClipboard();
    return false;
  }
  const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (!mem) {
    CloseClipboard();
    return false;
  }
  void* dst = GlobalLock(mem);
  if (!dst) {
    GlobalFree(mem);
    CloseClipboard();
    return false;
  }
  memcpy(dst, wide.c_str(), bytes);
  GlobalUnlock(mem);
  if (!SetClipboardData(CF_UNICODETEXT, mem)) {
    GlobalFree(mem);
    CloseClipboard();
    return false;
  }
  CloseClipboard();
  const DWORD seq = GetClipboardSequenceNumber();
  last_remote_clipboard_seq_.store(seq);
  last_seen_clipboard_seq_.store(seq);
  return true;
}

bool SyncService::ExecutePreparedRequest(const json::Value& request_val,
                                         HttpResponseData& response_out,
                                         std::string& error_out) {
  if (!request_val.is_object()) {
    error_out = "invalid_request_object";
    return false;
  }
  std::string method = request_val.get_string("method", "GET");
  std::string url = request_val.get_string("url");
  if (url.empty()) {
    error_out = "missing_request_url";
    return false;
  }
  std::vector<std::pair<std::string, std::string>> headers;
  const json::Value* headers_val = request_val.get("headers");
  if (headers_val && headers_val->is_array()) {
    for (const auto& entry : headers_val->as_array()) {
      if (entry.is_array() && entry.as_array().size() == 2) {
        headers.emplace_back(entry.as_array()[0].as_string(),
                             entry.as_array()[1].as_string());
      }
    }
  }
  std::string body_storage;
  const std::string* body_ptr = nullptr;
  const json::Value* body_val = request_val.get("body");
  if (body_val && body_val->is_string()) {
    body_storage = body_val->as_string();
    body_ptr = &body_storage;
  }

  response_out = ExecuteWinHttpRequest(method, url, headers, body_ptr);
  if (response_out.win32_error != 0) {
    error_out = "winhttp_error_" + std::to_string(response_out.win32_error);
    return false;
  }
  if (response_out.status == 401) {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (client_ && core_.IsLoaded()) {
      json::Value parsed;
      std::string err;
      core_.TakeJson(
          core_.client_handle_http_error(client_, response_out.status,
                                         "unauthorized_device"),
          parsed, err);
    }
  }
  return true;
}

void SyncService::EnqueueLocalClipboard(const std::string& text) {
  if (text.empty() || !running_.load()) {
    return;
  }
  std::string error;
  if (QueueClipboardSend(text, error)) {
    RequestOutboxFlush();
    return;
  }
  if (error != "no_active_peers") {
    if (error != "not_configured" && error != "auth_revoked") {
      SetLastError(error);
      Log("RimeFlow clipboard queue failed: " + error);
    }
    return;
  }
  // A just-paired client may not have refreshed its peer list yet. Keep the
  // clipboard text in memory only for this short retry path.
  {
    std::lock_guard<std::mutex> lock(send_mutex_);
    if (send_queue_.size() >= 8) {
      SecureZeroMemory(send_queue_.front().data(),
                       send_queue_.front().size());
      send_queue_.pop_front();
    }
    send_queue_.push_back(text);
  }
  send_cv_.notify_one();
}

bool SyncService::QueueClipboardSend(const std::string& text,
                                     std::string& error_out) {
  if (text.empty()) {
    error_out = "empty_clipboard";
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    json::Value dispatched;
    std::string dispatch_error;
    if (core_.TakeJson(
            core_.client_direct_dispatch_clipboard(
                client_, text.c_str(), NowUnixMs(), nullptr),
            dispatched, dispatch_error)) {
      if (dispatched.get_bool("handled", false)) {
        PersistStateLocked();
        error_out.clear();
        return true;
      }
    } else if (dispatch_error == "sync_disabled" ||
               dispatch_error == "auth_revoked") {
      error_out = dispatch_error;
      return false;
    }
    json::Value queued;
    if (!core_.TakeJson(
            core_.client_queue_clipboard_send(client_, text.c_str(),
                                              NowUnixMs(), nullptr),
            queued, error_out)) {
      return false;
    }
    const json::Value* items = queued.get("items");
    if (items && items->is_array() && !items->as_array().empty()) {
      if (!PersistStateLocked()) {
        Log("RimeFlow outbox state could not be persisted");
      }
    }
  }
  error_out.clear();
  return true;
}

bool SyncService::SendClipboardNow(const std::string& text,
                                   std::string& error_out) {
  if (!QueueClipboardSend(text, error_out)) {
    if (error_out != "no_active_peers") {
      return false;
    }
    std::string refresh_err;
    if (!RefreshDevices(refresh_err)) {
      error_out = refresh_err.empty() ? error_out : refresh_err;
      return false;
    }
    error_out.clear();
    if (!QueueClipboardSend(text, error_out)) {
      return false;
    }
  }
  return FlushOutboxNow(error_out);
}

void SyncService::RequestOutboxFlush() {
  flush_requested_.store(true);
  std::lock_guard<std::mutex> lock(send_mutex_);
  send_cv_.notify_one();
}

bool SyncService::FlushOutboxNow(std::string& error_out) {
  std::lock_guard<std::mutex> lock(outbox_mutex_);
  return FlushOutboxLocked(error_out);
}

bool SyncService::FlushOutboxLocked(std::string& error_out) {
  error_out.clear();
  json::Value prepared;
  std::string prepare_error;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(core_.client_prepare_outbox_flush(client_), prepared,
                        prepare_error)) {
      error_out = prepare_error;
    }
  }
  if (!prepare_error.empty()) {
    if (prepare_error == "not_configured") {
      const SyncStatusSnapshot status = GetStatus();
      if (status.server_url.empty() && !status.device_id.empty()) {
        // Serverless LAN-only group: pending envelopes wait for direct delivery.
        error_out.clear();
        return true;
      }
    }
    if (prepare_error != "not_configured") {
      SetLastError(prepare_error);
    }
    if (prepare_error == "auth_revoked") {
      TriggerReconnect();
    }
    return false;
  }

  const json::Value* items = prepared.get("items");
  if (!items || !items->is_array() || items->as_array().empty()) {
    return true;
  }

  bool had_permanent_failure = false;
  std::string last_permanent_error;
  for (const auto& item : items->as_array()) {
    const std::string message_id = item.get_string("message_id");
    const json::Value* request = item.get("request");
    if (message_id.empty() || !request) {
      error_out = "invalid_outbox_item";
      return false;
    }

    HttpResponseData response;
    std::string request_error;
    if (!ExecutePreparedRequest(*request, response, request_error)) {
      error_out = request_error;
      SetLastError(error_out);
      return false;
    }

    json::Value applied;
    std::string apply_error;
    bool revoked = false;
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (!client_ || !core_.IsLoaded()) {
        error_out = "core_not_loaded";
        return false;
      }
      if (!core_.TakeJson(
              core_.client_apply_outbox_response(
                  client_, message_id.c_str(), response.status,
                  response.body.c_str()),
              applied, apply_error)) {
        error_out = apply_error;
        revoked = (apply_error == "auth_revoked");
      }
      PersistStateLocked();
    }
    if (!apply_error.empty()) {
      SetLastError(apply_error);
      if (revoked) {
        TriggerReconnect();
      }
      return false;
    }

    const json::Value* outcome = applied.get("outcome");
    const bool retryable = outcome && outcome->get_bool("retryable", false);
    const std::string code =
        outcome ? outcome->get_string("error",
                                      "http_" + std::to_string(response.status))
                : "http_" + std::to_string(response.status);
    if (response.status >= 200 && response.status < 300) {
      SetLastError("");
      continue;
    }
    if (retryable) {
      error_out = code;
      SetLastError(error_out);
      return false;
    }
    had_permanent_failure = true;
    last_permanent_error = code;
    error_out = code;
    SetLastError(error_out);
  }
  if (had_permanent_failure) {
    error_out = last_permanent_error;
    SetLastError(last_permanent_error);
    return false;
  }
  return true;
}

bool SyncService::PullPendingNow(
    std::vector<ClipboardHistoryEntry>& received_out,
    std::string& error_out) {
  received_out.clear();
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_pending(client_, kPendingFetchLimit), prepared,
            error_out)) {
      return false;
    }
  }

  const json::Value* req = prepared.get("request");
  if (!req) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req, resp, error_out)) {
    return false;
  }

  json::Value processed;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_process_pending(client_, resp.status,
                                         resp.body.c_str(), NowUnixMs()),
            processed, error_out)) {
      return false;
    }
  }

  if (processed.get_bool("needs_peer_refresh", false)) {
    std::string refresh_err;
    if (RefreshDevices(refresh_err)) {
      if (!ExecutePreparedRequest(*req, resp, error_out)) {
        return false;
      }
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (!client_ || !core_.IsLoaded()) {
        error_out = "core_not_loaded";
        return false;
      }
      if (!core_.TakeJson(
              core_.client_process_pending(client_, resp.status,
                                           resp.body.c_str(), NowUnixMs()),
              processed, error_out)) {
        return false;
      }
    }
  }

  const json::Value* clipboards = processed.get("clipboards");
  if (clipboards && clipboards->is_array()) {
    for (const auto& item : clipboards->as_array()) {
      HandleEmittedClipboard(item);
      const json::Value* payload = item.get("payload");
      if (payload && payload->is_object()) {
        ClipboardHistoryEntry entry;
        entry.message_id = item.get_string("message_id");
        entry.sender_device_id = item.get_string("sender_device_id");
        entry.sender_display_name = item.get_string("sender_display_name");
        entry.text = payload->get_string("text");
        entry.copied_at_unix_ms = payload->get_int("copied_at_unix_ms", 0);
        received_out.push_back(std::move(entry));
      }
    }
  }

  const json::Value* ack_seq = processed.get("ack_sequence");
  if (ack_seq && ack_seq->is_number()) {
    uint64_t seq = ack_seq->as_uint(0);
    if (seq > 0) {
      json::Value ack_prep;
      std::string ack_err;
      bool have_ack_req = false;
      {
        std::lock_guard<std::mutex> lock(client_mutex_);
        if (client_ && core_.IsLoaded()) {
          have_ack_req = core_.TakeJson(core_.client_prepare_ack(client_, seq),
                                        ack_prep, ack_err);
        }
      }
      if (have_ack_req && ack_prep.get("request")) {
        HttpResponseData ack_resp;
        if (ExecutePreparedRequest(*ack_prep.get("request"), ack_resp,
                                   ack_err)) {
          std::lock_guard<std::mutex> lock(client_mutex_);
          if (client_ && core_.IsLoaded()) {
            json::Value applied;
            if (core_.TakeJson(
                    core_.client_apply_ack(client_, ack_resp.status,
                                           ack_resp.body.c_str()),
                    applied, ack_err)) {
              PersistStateLocked();
            }
          }
        }
      }
    }
  }
  return true;
}

bool SyncService::RegisterIfNeeded(const std::string& server_url,
                                   const std::string& display_name,
                                   std::string& error_out) {
  SyncStatusSnapshot st = GetStatus();
  if (!st.device_id.empty() && !st.group_id.empty() && !st.fatal_auth_error &&
      st.server_url == Trim(server_url)) {
    return true;
  }

  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    std::string name = display_name.empty() ? DefaultDisplayName() : display_name;
    if (!core_.TakeJson(
            core_.client_prepare_register(client_, Trim(server_url).c_str(),
                                          name.c_str(), "windows"),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* identity_val = prepared.get("identity");
  const json::Value* req_val = prepared.get("request");
  if (!identity_val || !req_val) {
    error_out = "invalid_register_prepare";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  std::string identity_json = identity_val->dump();
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
    } else {
      json::Value applied;
      ok = core_.TakeJson(
          core_.client_apply_register(client_, identity_json.c_str(),
                                      resp.status, resp.body.c_str()),
          applied, error_out);
      if (ok) {
        PersistStateLocked();
      }
    }
  }
  if (!identity_json.empty()) {
    SecureZeroMemory(identity_json.data(), identity_json.size());
  }
  if (ok) {
    TriggerReconnect();
  }
  return ok;
}

bool SyncService::CreateInvite(const std::string& server_url,
                               const std::string& display_name,
                               InviteInfo& out,
                               std::string& error_out) {
  out = InviteInfo{};
  if (!RegisterIfNeeded(server_url, display_name, error_out)) {
    return false;
  }

  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_create_invite(client_, NowUnixMs(), 0),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* invite_val = prepared.get("invite");
  const json::Value* req_val = prepared.get("request");
  if (!invite_val || !req_val) {
    error_out = "invalid_invite_prepare";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }
  if (resp.status < 200 || resp.status >= 300) {
    error_out = "http_" + std::to_string(resp.status);
    return false;
  }

  SyncStatusSnapshot st = GetStatus();
  out.server_url = st.server_url;
  out.invite_id = invite_val->get_string("invite_id");
  out.invite_secret = invite_val->get_string("invite_secret");
  out.invite_payload = invite_val->get_string("invite_payload");
  out.expires_at_unix_ms = invite_val->get_int("expires_at_unix_ms", 0);
  out.pair_uri = BuildPairUri(out.server_url, out.invite_id, out.invite_secret,
                              out.invite_payload);
  {
    std::lock_guard<std::mutex> lock(invite_mutex_);
    last_invite_id_ = out.invite_id;
  }
  return true;
}

bool SyncService::PollPairingRequests(const std::string& invite_id,
                                      std::vector<PairingRequestInfo>& out,
                                      std::string& error_out) {
  out.clear();
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_list_pairing_requests(client_,
                                                       invite_id.c_str()),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  json::Value parsed;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_parse_pairing_requests(client_, resp.status,
                                                resp.body.c_str()),
            parsed, error_out)) {
      return false;
    }
  }

  const json::Value* rows = parsed.get("requests");
  if (rows && rows->is_array()) {
    for (const auto& row : rows->as_array()) {
      PairingRequestInfo info;
      info.request_id = row.get_string("request_id");
      info.device_id = row.get_string("device_id");
      info.display_name = row.get_string("display_name");
      info.platform = row.get_string("platform");
      info.join_payload = row.get_string("join_payload");
      info.expires_at = row.get_int("expires_at", 0);

      json::Value join_obj;
      if (json::Value::parse(info.join_payload, join_obj) &&
          join_obj.is_object()) {
        info.joiner_ed25519_public_key =
            join_obj.get_string("joiner_ed25519_public_key");
        if (info.display_name.empty()) {
          info.display_name = join_obj.get_string("joiner_display_name");
        }
      }
      out.push_back(std::move(info));
    }
  }
  return true;
}

bool SyncService::ConfirmPairingRequest(const std::string& invite_id,
                                        const std::string& request_id,
                                        const std::string& join_payload,
                                        std::string& error_out) {
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_confirm_request(
                client_, invite_id.c_str(), request_id.c_str(),
                join_payload.c_str(), NowUnixMs()),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }
  if (resp.status < 200 || resp.status >= 300) {
    error_out = "http_" + std::to_string(resp.status);
    return false;
  }

  std::string refresh_err;
  RefreshDevices(refresh_err);
  TriggerReconnect();
  return true;
}

bool SyncService::JoinByUri(const std::string& pair_uri,
                            const std::string& display_name,
                            JoinSessionInfo& out,
                            std::string& error_out) {
  out = JoinSessionInfo{};
  std::string server_url, invite_id, invite_secret, invite_payload;
  if (!ParsePairUri(pair_uri, server_url, invite_id, invite_secret,
                    invite_payload)) {
    error_out = "invalid_pair_uri";
    return false;
  }

  std::string name = display_name.empty() ? DefaultDisplayName() : display_name;
  json::Value id_resp;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(core_.generate_identity(name.c_str(), "windows"),
                        id_resp, error_out)) {
      return false;
    }
  }

  const json::Value* identity_val = id_resp.get("identity");
  if (!identity_val || !identity_val->is_object()) {
    error_out = "invalid_identity";
    return false;
  }
  std::string identity_json = identity_val->dump();
  out.server_url = server_url;
  out.local_device_id = identity_val->get_string("device_id");
  out.local_ed25519_public_key = identity_val->get_string("ed25519_public_key");

  json::Value prepared;
  bool prep_ok = false;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (client_ && core_.IsLoaded()) {
      prep_ok = core_.TakeJson(
          core_.client_prepare_join_invite(
              client_, server_url.c_str(), identity_json.c_str(),
              invite_id.c_str(), invite_secret.c_str(), invite_payload.c_str(),
              NowUnixMs()),
          prepared, error_out);
    } else {
      error_out = "core_not_loaded";
    }
  }
  if (!identity_json.empty()) {
    SecureZeroMemory(identity_json.data(), identity_json.size());
  }
  if (!prep_ok) {
    return false;
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  json::Value applied;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_apply_join(client_, invite_id.c_str(),
                                    invite_payload.c_str(), resp.status,
                                    resp.body.c_str()),
            applied, error_out)) {
      return false;
    }
  }

  const json::Value* attempt = applied.get("attempt");
  if (!attempt || !attempt->is_object()) {
    error_out = "missing_attempt";
    return false;
  }
  out.attempt_json = attempt->dump();
  out.expires_at = attempt->get_int("expires_at", 0);
  return true;
}

bool SyncService::CreateLanInvite(const std::string& display_name,
                                  LanInviteInfo& out,
                                  std::string& error_out) {
  out = LanInviteInfo{};
  error_out.clear();
  const std::string name =
      display_name.empty() ? DefaultDisplayName() : display_name;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    json::Value status_json;
    std::string status_err;
    if (!core_.TakeJson(core_.client_status(client_), status_json,
                        status_err)) {
      error_out = status_err;
      return false;
    }
    const json::Value* st = status_json.get("status");
    if (!st || !st->is_object()) {
      error_out = "invalid_status";
      return false;
    }
    const std::string device_id = st->get_string("device_id");
    const std::string group_id = st->get_string("group_id");
    const bool fatal = st->get_bool("fatal_auth_error", false);
    if (device_id.empty() || group_id.empty() || fatal) {
      json::Value id_resp;
      if (!core_.TakeJson(core_.generate_identity(name.c_str(), "windows"),
                          id_resp, error_out)) {
        return false;
      }
      const json::Value* identity = id_resp.get("identity");
      if (!identity || !identity->is_object()) {
        error_out = "invalid_identity";
        return false;
      }
      std::string identity_json = identity->dump();
      json::Value owner_status;
      const bool init_ok = core_.TakeJson(
          core_.client_init_local_owner(client_, identity_json.c_str(),
                                        NowUnixMs()),
          owner_status, error_out);
      if (!identity_json.empty()) {
        SecureZeroMemory(identity_json.data(), identity_json.size());
      }
      if (!init_ok) {
        return false;
      }
    } else if (!st->get_bool("is_owner", false)) {
      error_out = "owner_only";
      return false;
    }

    json::Value created;
    if (!core_.TakeJson(
            core_.client_create_lan_invite(client_, NowUnixMs(), 0), created,
            error_out)) {
      return false;
    }
    out.uri = created.get_string("uri");
    const json::Value* invite = created.get("invite");
    if (invite && invite->is_object()) {
      out.expires_at_unix_ms = invite->get_int("expires_at_unix_ms", 0);
    }

    json::Value state_resp;
    std::string state_err;
    if (core_.TakeJson(core_.client_export_state(client_), state_resp,
                       state_err)) {
      const json::Value* state = state_resp.get("state");
      const json::Value* identity =
          state && state->is_object() ? state->get("identity") : nullptr;
      if (identity && identity->is_object()) {
        out.public_key = identity->get_string("ed25519_public_key");
      }
    }
    PersistStateLocked();
  }
  if (out.uri.empty()) {
    error_out = "missing_lan_invite_uri";
    return false;
  }
  TriggerReconnect();
  return true;
}

bool SyncService::AcceptLanInvite(const std::string& invite_uri,
                                  const std::string& display_name,
                                  LanJoinResult& out,
                                  std::string& error_out) {
  out = LanJoinResult{};
  error_out.clear();
  const std::string name =
      display_name.empty() ? DefaultDisplayName() : display_name;
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    error_out = "core_not_loaded";
    return false;
  }
  json::Value status_json;
  std::string status_err;
  if (core_.TakeJson(core_.client_status(client_), status_json, status_err)) {
    const json::Value* st = status_json.get("status");
    if (st && st->is_object() && !st->get_string("device_id").empty() &&
        !st->get_string("group_id").empty()) {
      error_out = "already_paired";
      return false;
    }
  }

  json::Value id_resp;
  if (!core_.TakeJson(core_.generate_identity(name.c_str(), "windows"),
                      id_resp, error_out)) {
    return false;
  }
  const json::Value* identity = id_resp.get("identity");
  if (!identity || !identity->is_object()) {
    error_out = "invalid_identity";
    return false;
  }
  std::string identity_json = identity->dump();
  out.public_key = identity->get_string("ed25519_public_key");

  json::Value accepted;
  const bool ok = core_.TakeJson(
      core_.client_accept_lan_invite(client_, identity_json.c_str(),
                                     invite_uri.c_str(), NowUnixMs()),
      accepted, error_out);
  if (!identity_json.empty()) {
    SecureZeroMemory(identity_json.data(), identity_json.size());
  }
  if (!ok) {
    out = LanJoinResult{};
    return false;
  }
  out.join_uri = accepted.get_string("uri");
  const std::string returned_key = accepted.get_string("public_key");
  if (!returned_key.empty()) {
    out.public_key = returned_key;
  }
  PersistStateLocked();
  if (out.join_uri.empty()) {
    error_out = "missing_join_uri";
    return false;
  }
  return true;
}

bool SyncService::InspectLanJoin(const std::string& join_uri,
                                 LanJoinInfo& out,
                                 std::string& error_out) {
  out = LanJoinInfo{};
  error_out.clear();
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    error_out = "core_not_loaded";
    return false;
  }
  json::Value parsed;
  if (!core_.TakeJson(core_.client_inspect_lan_join(client_, join_uri.c_str()),
                      parsed, error_out)) {
    return false;
  }
  const json::Value* info = parsed.get("info");
  if (!info || !info->is_object()) {
    error_out = "invalid_lan_join";
    return false;
  }
  out.invite_id = info->get_string("invite_id");
  out.device_id = info->get_string("device_id");
  out.display_name = info->get_string("display_name");
  out.platform = info->get_string("platform");
  out.ed25519_public_key = info->get_string("ed25519_public_key");
  return true;
}

bool SyncService::ConfirmLanJoin(const std::string& join_uri,
                                 std::string& confirm_uri,
                                 std::string& error_out) {
  confirm_uri.clear();
  error_out.clear();
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    json::Value confirmed;
    if (!core_.TakeJson(
            core_.client_confirm_lan_join(client_, join_uri.c_str(),
                                          NowUnixMs()),
            confirmed, error_out)) {
      return false;
    }
    confirm_uri = confirmed.get_string("uri");
    PersistStateLocked();
  }
  if (confirm_uri.empty()) {
    error_out = "missing_confirm_uri";
    return false;
  }
  StopDirect();
  TriggerReconnect();
  return true;
}

bool SyncService::FinishLanJoin(const std::string& confirm_uri,
                                std::string& error_out) {
  error_out.clear();
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    json::Value finished;
    if (!core_.TakeJson(
            core_.client_finish_lan_join(client_, confirm_uri.c_str(),
                                         NowUnixMs()),
            finished, error_out)) {
      return false;
    }
    PersistStateLocked();
  }
  TriggerReconnect();
  return true;
}

bool SyncService::PollJoinStatus(const std::string& attempt_json,
                                 JoinPollResult& out,
                                 std::string& error_out) {
  out = JoinPollResult{};
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_poll_join_status(client_,
                                                  attempt_json.c_str()),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  json::Value applied;
  bool confirmed = false;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_apply_join_status(client_, attempt_json.c_str(),
                                           resp.status, resp.body.c_str()),
            applied, error_out)) {
      return false;
    }
    const json::Value* outcome = applied.get("outcome");
    if (outcome && outcome->is_object()) {
      out.status = outcome->get_string("status");
      out.group_id = outcome->get_string("group_id");
      out.device_id = outcome->get_string("device_id");
      if (out.status == "confirmed") {
        PersistStateLocked();
        confirmed = true;
      }
    }
  }
  if (confirmed) {
    std::string refresh_err;
    RefreshDevices(refresh_err);
    TriggerReconnect();
  }
  return true;
}

bool SyncService::RefreshDevices(std::string& error_out) {
  {
    const SyncStatusSnapshot status = GetStatus();
    if (status.server_url.empty()) {
      if (status.device_id.empty() || status.group_id.empty()) {
        error_out = "not_configured";
        return false;
      }
      error_out.clear();
      return true;
    }
  }
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(core_.client_prepare_list_devices(client_), prepared,
                        error_out)) {
      return false;
    }
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    error_out = "core_not_loaded";
    return false;
  }
  json::Value applied;
  if (!core_.TakeJson(
          core_.client_apply_devices(client_, resp.status, resp.body.c_str()),
          applied, error_out)) {
    return false;
  }
  PersistStateLocked();
  return true;
}

bool SyncService::GetDevices(std::vector<PeerInfo>& out, std::string& error_out) {
  out.clear();
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (!client_ || !core_.IsLoaded()) {
    error_out = "core_not_loaded";
    return false;
  }
  json::Value parsed;
  if (!core_.TakeJson(core_.client_export_state(client_), parsed, error_out)) {
    return false;
  }
  const json::Value* state = parsed.get("state");
  if (!state || !state->is_object()) {
    error_out = "invalid_state";
    return false;
  }
  const json::Value* peers = state->get("peers");
  if (!peers || !peers->is_array()) {
    return true;
  }
  for (const auto& row : peers->as_array()) {
    PeerInfo info;
    info.device_id = row.get_string("device_id");
    info.display_name = row.get_string("display_name");
    info.platform = row.get_string("platform");
    info.status = row.get_string("status", "active");
    if (!info.device_id.empty()) {
      out.push_back(std::move(info));
    }
  }
  return true;
}

std::string SyncService::GetLastInviteId() const {
  std::lock_guard<std::mutex> lock(invite_mutex_);
  return last_invite_id_;
}

bool SyncService::RevokeDevice(const std::string& target_device_id,
                               std::string& error_out) {
  if (GetStatus().server_url.empty()) {
    error_out = "relay_not_configured";
    return false;
  }
  json::Value prepared;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    if (!core_.TakeJson(
            core_.client_prepare_revoke_device(client_,
                                               target_device_id.c_str()),
            prepared, error_out)) {
      return false;
    }
  }

  const json::Value* req_val = prepared.get("request");
  if (!req_val) {
    error_out = "missing_request";
    return false;
  }

  HttpResponseData resp;
  if (!ExecutePreparedRequest(*req_val, resp, error_out)) {
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      error_out = "core_not_loaded";
      return false;
    }
    json::Value applied;
    if (!core_.TakeJson(
            core_.client_apply_revoke(client_, target_device_id.c_str(),
                                      resp.status, resp.body.c_str()),
            applied, error_out)) {
      return false;
    }
    PersistStateLocked();
  }
  std::string refresh_err;
  RefreshDevices(refresh_err);
  return true;
}

void SyncService::SendWorkerLoop() {
  while (running_.load()) {
    std::string text;
    bool flush_requested = false;
    {
      std::unique_lock<std::mutex> lock(send_mutex_);
      const bool woke = send_cv_.wait_for(lock, std::chrono::seconds(15), [this] {
        return !running_.load() || !send_queue_.empty() ||
               flush_requested_.load();
      });
      if (!running_.load()) {
        break;
      }
      if (!send_queue_.empty()) {
        text = std::move(send_queue_.front());
        send_queue_.pop_front();
      }
      flush_requested =
          flush_requested_.exchange(false) || !woke;
    }
    if (!text.empty()) {
      std::string err;
      if (!SendClipboardNow(text, err) && err != "not_configured" &&
          err != "no_active_peers" && err != "auth_revoked") {
        SetLastError(err);
        Log("RimeFlow clipboard send deferred: " + err);
      }
      SecureZeroMemory(text.data(), text.size());
      continue;
    }
    if (flush_requested) {
      const SyncStatusSnapshot status = GetStatus();
      if (status.core_loaded && status.pending_outbox_count > 0 &&
          !status.fatal_auth_error) {
        std::string err;
        if (!FlushOutboxNow(err) && err != "not_configured" &&
            err != "auth_revoked" && !err.empty()) {
          SetLastError(err);
          Log("RimeFlow outbox flush failed: " + err);
        }
      }
    }
  }
}

void SyncService::RefreshDirectStatusLocked() {
  if (!client_ || !core_.IsLoaded()) {
    direct_running_ = false;
    direct_peer_count_ = 0;
    return;
  }
  json::Value parsed;
  std::string err;
  if (!core_.TakeJson(core_.client_direct_status(client_), parsed, err)) {
    direct_running_ = false;
    direct_peer_count_ = 0;
    return;
  }
  direct_running_ = parsed.get_bool("running", false);
  const json::Value* connected = parsed.get("connected");
  direct_peer_count_ = (connected && connected->is_array())
                           ? connected->as_array().size()
                           : 0;
}

void SyncService::EnsureDirectStartedLocked() {
  if (!client_ || !core_.IsLoaded() || direct_running_) {
    return;
  }
  json::Value status_json;
  std::string err;
  if (!core_.TakeJson(core_.client_status(client_), status_json, err)) {
    return;
  }
  const json::Value* st = status_json.get("status");
  if (!st || !st->get_bool("sync_clipboard", false) ||
      st->get_bool("fatal_auth_error", false) ||
      st->get_string("device_id").empty() ||
      !st->get_bool("has_roster", false) ||
      st->get_bool("roster_conflict", false)) {
    return;
  }
  json::Value started;
  std::string start_error;
  if (core_.TakeJson(core_.client_direct_start(client_, 0, 0), started,
                     start_error)) {
    direct_running_ = true;
    RefreshDirectStatusLocked();
  } else if (start_error != "roster_missing" &&
             start_error != "sync_disabled" &&
             start_error.rfind("missing_", 0) != 0) {
    SetLastError(start_error);
  }
}

void SyncService::StopDirect() {
  std::lock_guard<std::mutex> lock(client_mutex_);
  if (client_ && core_.IsLoaded() && direct_running_) {
    json::Value ignored;
    std::string err;
    core_.TakeJson(core_.client_direct_stop(client_), ignored, err);
  }
  direct_running_ = false;
  direct_peer_count_ = 0;
}

void SyncService::SyncGroupRosterIfOwner() {
  std::string roster_json;
  json::Value requests;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      return;
    }
    json::Value status_json;
    std::string err;
    if (!core_.TakeJson(core_.client_status(client_), status_json, err)) {
      return;
    }
    const json::Value* st = status_json.get("status");
    if (!st || !st->get_bool("is_owner", false) ||
        st->get_string("server_url").empty() ||
        st->get_bool("roster_conflict", false) ||
        !st->get_bool("sync_clipboard", false)) {
      return;
    }
    json::Value issued;
    if (!core_.TakeJson(
            core_.client_issue_group_roster(client_, NowUnixMs()), issued,
            err)) {
      return;
    }
    const json::Value* roster = issued.get("roster");
    if (!roster) {
      return;
    }
    PersistStateLocked();
    roster_json = roster->dump();
    if (roster_json == last_sent_roster_json_) {
      return;
    }
    json::Value prepared;
    if (!core_.TakeJson(
            core_.client_prepare_group_roster_send(
                client_, roster_json.c_str(), NowUnixMs()),
            prepared, err)) {
      return;
    }
    const json::Value* reqs = prepared.get("requests");
    if (!reqs || !reqs->is_array()) {
      return;
    }
    requests = *reqs;
  }

  bool all_ok = true;
  for (const auto& req_val : requests.as_array()) {
    HttpResponseData resp;
    std::string request_error;
    if (!ExecutePreparedRequest(req_val, resp, request_error) ||
        resp.status < 200 || resp.status >= 300) {
      all_ok = false;
      if (!request_error.empty()) {
        SetLastError(request_error);
      }
      break;
    }
  }
  if (all_ok) {
    std::lock_guard<std::mutex> lock(client_mutex_);
    last_sent_roster_json_ = roster_json;
  }
}

void SyncService::PollDirectEvents() {
  json::Value events_resp;
  {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (!client_ || !core_.IsLoaded()) {
      return;
    }
    std::string err;
    if (!core_.TakeJson(
            core_.client_direct_poll_events(client_, 32), events_resp, err)) {
      return;
    }
  }
  const json::Value* events = events_resp.get("events");
  if (!events || !events->is_array()) {
    return;
  }
  bool persist = false;
  bool refresh_status = false;
  for (const auto& event : events->as_array()) {
    const std::string type = event.get_string("type");
    if (type == "clipboard") {
      const json::Value* item = event.get("item");
      if (item) {
        HandleEmittedClipboard(*item);
        persist = true;
      }
    } else if (type == "roster_updated") {
      persist = true;
    } else if (type == "peer_connected" || type == "peer_disconnected") {
      refresh_status = true;
    } else if (type == "direct_error") {
      const std::string code = event.get_string("code");
      if (!code.empty() && code != "io_error" && code != "tls_error") {
        SetLastError("direct_" + code);
      }
    }
  }
  if (persist || refresh_status) {
    std::lock_guard<std::mutex> lock(client_mutex_);
    if (persist) {
      PersistStateLocked();
    }
    if (refresh_status) {
      RefreshDirectStatusLocked();
    }
  }
}

void SyncService::DirectWorkerLoop() {
  int tick = 0;
  while (running_.load()) {
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      EnsureDirectStartedLocked();
    }
    PollDirectEvents();
    if (++tick >= 8) {
      tick = 0;
      SyncGroupRosterIfOwner();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
  }
}

void SyncService::WsWorkerLoop() {
  while (running_.load()) {
    reconnect_requested_.store(false);

    bool relay_configured = false;
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (client_ && core_.IsLoaded()) {
        json::Value status_json;
        std::string status_err;
        if (core_.TakeJson(core_.client_status(client_), status_json,
                           status_err)) {
          const json::Value* st = status_json.get("status");
          relay_configured = st && !st->get_string("server_url").empty();
        }
      }
    }
    if (!relay_configured) {
      std::unique_lock<std::mutex> lock(ws_cv_mutex_);
      ws_cv_.wait_for(lock, std::chrono::seconds(5), [this] {
        return !running_.load() || reconnect_requested_.load();
      });
      continue;
    }

    std::string ws_url;
    std::string hello_frame;
    std::string start_err;
    bool can_connect = false;
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (client_ && core_.IsLoaded()) {
        json::Value started;
        if (core_.TakeJson(core_.client_start(client_), started, start_err)) {
          ws_url = started.get_string("ws_url");
          hello_frame = started.get_string("hello_frame");
          can_connect = !ws_url.empty() && !hello_frame.empty();
        }
      }
    }

    if (!can_connect) {
      // Wait until pairing completes or reconnect is requested.
      std::unique_lock<std::mutex> lock(ws_cv_mutex_);
      ws_cv_.wait_for(lock, std::chrono::seconds(5), [this] {
        return !running_.load() || reconnect_requested_.load();
      });
      continue;
    }

    // Refresh peer list before/around connecting so member certificates are fresh.
    std::string refresh_err;
    RefreshDevices(refresh_err);

    WinHttpWebSocket ws;
    {
      std::lock_guard<std::mutex> lock(active_ws_mutex_);
      active_ws_ = &ws;
    }

    DWORD connect_err = 0;
    bool connected = ws.Connect(ws_url, connect_err);
    if (connected) {
      SetLastError("");
      if (!ws.SendText(hello_frame)) {
        connected = false;
      } else {
        RequestOutboxFlush();
      }
    } else {
      SetLastError("ws_connect_error_" + std::to_string(connect_err));
    }

    if (!hello_frame.empty()) {
      SecureZeroMemory(hello_frame.data(), hello_frame.size());
    }

    while (connected && running_.load() && !reconnect_requested_.load()) {
      std::string frame;
      bool timed_out = false;
      if (ws.ReceiveText(frame, timed_out)) {
        json::Value actions_resp;
        std::string frame_err;
        bool parsed_ok = false;
        {
          std::lock_guard<std::mutex> lock(client_mutex_);
          if (client_ && core_.IsLoaded()) {
            parsed_ok = core_.TakeJson(
                core_.client_handle_ws_frame(client_, frame.c_str(),
                                             NowUnixMs()),
                actions_resp, frame_err);
            PersistStateLocked();
          }
        }
        if (parsed_ok) {
          const json::Value* actions = actions_resp.get("actions");
          bool should_close = false;
          if (actions && actions->is_array()) {
            HandleWsActions(*actions, ws, should_close);
          }
          if (should_close) {
            break;
          }
        }
      } else if (timed_out) {
        // Send keepalive ping frame on idle receive timeout.
        std::string ping_frame;
        {
          std::lock_guard<std::mutex> lock(client_mutex_);
          if (client_ && core_.IsLoaded()) {
            json::Value ping_resp;
            std::string ping_err;
            if (core_.TakeJson(core_.client_ws_ping_frame(client_), ping_resp,
                               ping_err)) {
              ping_frame = ping_resp.get_string("frame");
            }
          }
        }
        if (!ping_frame.empty() && !ws.SendText(ping_frame)) {
          break;
        }
      } else {
        break;
      }
    }

    ws.Close();
    {
      std::lock_guard<std::mutex> lock(active_ws_mutex_);
      active_ws_ = nullptr;
    }

    if (!running_.load()) {
      break;
    }
    if (reconnect_requested_.load()) {
      continue;
    }

    uint64_t delay_ms = 0;
    bool should_reconnect = false;
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (client_ && core_.IsLoaded()) {
        json::Value disc;
        std::string disc_err;
        if (core_.TakeJson(core_.client_ws_disconnected(client_), disc,
                           disc_err)) {
          const json::Value* d = disc.get("delay_ms");
          if (d && d->is_number()) {
            delay_ms = d->as_uint(1000);
            should_reconnect = true;
          }
        }
      }
    }

    if (!should_reconnect) {
      std::unique_lock<std::mutex> lock(ws_cv_mutex_);
      ws_cv_.wait_for(lock, std::chrono::seconds(5), [this] {
        return !running_.load() || reconnect_requested_.load();
      });
      continue;
    }

    std::unique_lock<std::mutex> lock(ws_cv_mutex_);
    ws_cv_.wait_for(lock, std::chrono::milliseconds(delay_ms), [this] {
      return !running_.load() || reconnect_requested_.load();
    });
  }
}

void SyncService::HandleWsActions(const json::Value& actions_val,
                                  WinHttpWebSocket& ws,
                                  bool& should_close_ws) {
  should_close_ws = false;
  for (const auto& action : actions_val.as_array()) {
    std::string kind = action.get_string("action");
    if (kind == "send_frame") {
      std::string frame_json = action.get_string("json");
      if (!frame_json.empty() && !ws.SendText(frame_json)) {
        should_close_ws = true;
      }
    } else if (kind == "fetch_pending") {
      std::vector<ClipboardHistoryEntry> pulled;
      std::string err;
      PullPendingNow(pulled, err);
    } else if (kind == "refresh_peers") {
      std::string err;
      RefreshDevices(err);
    } else if (kind == "emit_clipboard") {
      HandleEmittedClipboard(action);
    } else if (kind == "ack") {
      uint64_t seq = action.get_uint("server_sequence", 0);
      if (seq > 0) {
        std::string ack_frame;
        {
          std::lock_guard<std::mutex> lock(client_mutex_);
          if (client_ && core_.IsLoaded()) {
            json::Value resp;
            std::string err;
            if (core_.TakeJson(core_.client_ws_ack_frame(client_, seq), resp,
                               err)) {
              ack_frame = resp.get_string("frame");
            }
          }
        }
        if (!ack_frame.empty()) {
          ws.SendText(ack_frame);
        }
      }
    } else if (kind == "fatal_auth") {
      std::string code = action.get_string("code", "device_revoked");
      SetLastError(code);
      Log("RimeFlow sync halted due to auth revocation: " + code);
      should_close_ws = true;
    } else if (kind == "close") {
      should_close_ws = true;
    } else if (kind == "server_error") {
      std::string code = action.get_string("code", "server_error");
      SetLastError(code);
      Log("RimeFlow server error: " + code);
    }
  }
}

void SyncService::HandleEmittedClipboard(const json::Value& item_val) {
  const json::Value* payload = item_val.get("payload");
  if (!payload || !payload->is_object()) {
    return;
  }
  ClipboardHistoryEntry entry;
  entry.message_id = item_val.get_string("message_id");
  entry.sender_device_id = item_val.get_string("sender_device_id");
  entry.sender_display_name = item_val.get_string("sender_display_name");
  entry.text = payload->get_string("text");
  entry.copied_at_unix_ms = payload->get_int("copied_at_unix_ms", NowUnixMs());
  bool should_auto_write = item_val.get_bool("should_auto_write", false);

  if (entry.text.empty()) {
    return;
  }

  {
    std::lock_guard<std::mutex> lock(history_mutex_);
    history_.push_front(entry);
    while (history_.size() > kMaxHistoryEntries) {
      history_.pop_back();
    }
  }

  ClipboardReceivedCallback cb;
  {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    cb = clipboard_cb_;
  }
  if (cb) {
    cb(entry);
  }

  if (should_auto_write) {
    {
      std::lock_guard<std::mutex> lock(client_mutex_);
      if (client_ && core_.IsLoaded()) {
        json::Value ignored;
        std::string err;
        core_.TakeJson(
            core_.client_record_remote_write(client_, entry.text.c_str(),
                                             NowUnixMs()),
            ignored, err);
      }
    }
    PostRemoteClipboardWrite(entry.text);
  }
}

void SyncService::PostRemoteClipboardWrite(const std::string& text) {
  {
    std::lock_guard<std::mutex> lock(clip_write_mutex_);
    pending_remote_write_ = text;
  }
  HWND hwnd = clip_hwnd_.load();
  if (hwnd) {
    PostMessageW(hwnd, WM_APP_WRITE_CLIPBOARD, 0, 0);
  }
}

bool SyncService::WriteClipboardTextOnListenerThread(const std::string& text) {
  std::wstring wide = Utf8ToWide(text);
  if (wide.empty() && !text.empty()) {
    return false;
  }
  HWND hwnd = clip_hwnd_.load();
  bool opened = false;
  for (int attempt = 0; attempt < 5; ++attempt) {
    if (OpenClipboard(hwnd)) {
      opened = true;
      break;
    }
    Sleep(20);
  }
  if (!opened) {
    return false;
  }
  EmptyClipboard();
  size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (!mem) {
    CloseClipboard();
    return false;
  }
  void* dst = GlobalLock(mem);
  if (!dst) {
    GlobalFree(mem);
    CloseClipboard();
    return false;
  }
  memcpy(dst, wide.c_str(), bytes);
  GlobalUnlock(mem);
  if (!SetClipboardData(CF_UNICODETEXT, mem)) {
    GlobalFree(mem);
    CloseClipboard();
    return false;
  }
  CloseClipboard();
  DWORD seq = GetClipboardSequenceNumber();
  last_remote_clipboard_seq_.store(seq);
  last_seen_clipboard_seq_.store(seq);
  return true;
}

void SyncService::OnClipboardUpdateMessage() {
  DWORD seq = GetClipboardSequenceNumber();
  DWORD prev_seen = last_seen_clipboard_seq_.exchange(seq);
  if (seq == prev_seen || seq == last_remote_clipboard_seq_.load()) {
    return;
  }
  const SyncStatusSnapshot status = GetStatus();
  if (!status.core_loaded || !status.sync_clipboard) {
    last_seen_clipboard_seq_.store(seq);
    return;
  }
  if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
    return;
  }
  HWND hwnd = clip_hwnd_.load();
  bool opened = false;
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (OpenClipboard(hwnd)) {
      opened = true;
      break;
    }
    Sleep(15);
  }
  if (!opened) {
    return;
  }
  std::string utf8_text;
  HANDLE data = GetClipboardData(CF_UNICODETEXT);
  if (data) {
    const wchar_t* locked = static_cast<const wchar_t*>(GlobalLock(data));
    if (locked) {
      utf8_text = WideToUtf8(std::wstring(locked));
      GlobalUnlock(data);
    }
  }
  CloseClipboard();

  if (!utf8_text.empty()) {
    EnqueueLocalClipboard(utf8_text);
    SecureZeroMemory(utf8_text.data(), utf8_text.size());
  }
}

LRESULT CALLBACK SyncService::ClipboardWndProc(HWND hwnd,
                                               UINT msg,
                                               WPARAM wParam,
                                               LPARAM lParam) {
  auto* self =
      reinterpret_cast<SyncService*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
    case WM_NCCREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
      return TRUE;
    }
    case WM_CLIPBOARDUPDATE:
      if (self) {
        self->OnClipboardUpdateMessage();
      }
      return 0;
    case WM_APP_WRITE_CLIPBOARD:
      if (self) {
        std::string text;
        {
          std::lock_guard<std::mutex> lock(self->clip_write_mutex_);
          text = std::move(self->pending_remote_write_);
          self->pending_remote_write_.clear();
        }
        if (!text.empty()) {
          self->WriteClipboardTextOnListenerThread(text);
          SecureZeroMemory(text.data(), text.size());
        }
      }
      return 0;
    case WM_CLOSE:
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      RemoveClipboardFormatListener(hwnd);
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

void SyncService::ClipboardThreadMain() {
  static const wchar_t kClassName[] = L"RimeFlowClipboardListenerWindow";
  HINSTANCE hInst = GetModuleHandleW(nullptr);

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = &SyncService::ClipboardWndProc;
  wc.hInstance = hInst;
  wc.lpszClassName = kClassName;
  RegisterClassExW(&wc);

  HWND hwnd = CreateWindowExW(0, kClassName, L"RimeFlowClipboardListener", 0, 0,
                              0, 0, 0, HWND_MESSAGE, nullptr, hInst, this);
  if (!hwnd) {
    Log("RimeFlow clipboard listener window creation failed");
    return;
  }
  clip_hwnd_.store(hwnd);
  if (!AddClipboardFormatListener(hwnd)) {
    Log("RimeFlow AddClipboardFormatListener failed");
  }

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  clip_hwnd_.store(nullptr);
}

}  // namespace sync
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
