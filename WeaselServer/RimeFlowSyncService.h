#pragma once

#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "RimeFlowCoreLoader.h"
#include "RimeFlowDpapiStore.h"
#include "RimeFlowJson.h"
#include "RimeFlowWinHttp.h"

namespace rimeflow {
namespace sync {

struct SyncStatusSnapshot {
  bool core_loaded = false;
  std::string phase = "stopped";
  std::string server_url;
  std::string device_id;
  std::string group_id;
  size_t peer_count = 0;
  uint64_t cursor = 0;
  uint64_t group_epoch = 1;
  size_t pending_outbox_count = 0;
  bool fatal_auth_error = false;
  bool sync_clipboard = false;
  bool auto_write = false;
  bool is_owner = false;
  bool has_roster = false;
  bool direct_running = false;
  size_t direct_peer_count = 0;
  std::string last_error;
};

struct ClipboardHistoryEntry {
  std::string message_id;
  std::string sender_device_id;
  std::string sender_display_name;
  std::string text;
  int64_t copied_at_unix_ms = 0;
};

struct InviteInfo {
  std::string server_url;
  std::string invite_id;
  std::string invite_secret;
  std::string invite_payload;
  std::string pair_uri;
  int64_t expires_at_unix_ms = 0;
};

struct PairingRequestInfo {
  std::string request_id;
  std::string device_id;
  std::string display_name;
  std::string platform;
  std::string join_payload;
  std::string joiner_ed25519_public_key;
  int64_t expires_at = 0;
};

struct JoinSessionInfo {
  std::string server_url;
  std::string local_device_id;
  std::string local_ed25519_public_key;
  std::string attempt_json;
  int64_t expires_at = 0;
};

struct JoinPollResult {
  std::string status;  // "pending", "confirmed", "rejected", "expired"
  std::string group_id;
  std::string device_id;
};

struct PeerInfo {
  std::string device_id;
  std::string display_name;
  std::string platform;
  std::string status;
};

struct LanInviteInfo {
  std::string uri;
  std::string public_key;
  int64_t expires_at_unix_ms = 0;
};

struct LanJoinInfo {
  std::string invite_id;
  std::string device_id;
  std::string display_name;
  std::string platform;
  std::string ed25519_public_key;
};

struct LanJoinResult {
  std::string join_uri;
  std::string public_key;
};

class SyncService {
 public:
  using LogCallback = std::function<void(const std::string&)>;
  using ClipboardReceivedCallback =
      std::function<void(const ClipboardHistoryEntry&)>;

  SyncService();
  ~SyncService();

  SyncService(const SyncService&) = delete;
  SyncService& operator=(const SyncService&) = delete;

  void SetLogCallback(LogCallback cb);
  void SetClipboardReceivedCallback(ClipboardReceivedCallback cb);

  bool Start(const std::filesystem::path& dll_path = {},
             const std::filesystem::path& state_path = {},
             bool enable_clipboard_listener = true);
  void Stop();

  bool IsCoreLoaded() const;
  SyncStatusSnapshot GetStatus();

  bool SetSyncClipboard(bool enabled);
  bool SetAutoWrite(bool enabled);
  void TriggerReconnect();

  std::vector<ClipboardHistoryEntry> GetClipboardHistory();
  bool CopyHistoryItemToClipboard(size_t index);
  bool CopyHistoryEntryToClipboard(const ClipboardHistoryEntry& entry);
  // Writes local-only sensitive text (for example a pairing invite) without
  // forwarding it through clipboard sync.
  bool CopyTextToClipboardLocalOnly(const std::string& text);

  // Sends a clipboard string asynchronously via the outbound queue.
  void EnqueueLocalClipboard(const std::string& text);
  // Synchronously sends a clipboard string (for testing or direct action).
  bool SendClipboardNow(const std::string& text, std::string& error_out);
  // Retries persisted outbox items through the shared HTTP transport.
  bool FlushOutboxNow(std::string& error_out);
  void RequestOutboxFlush();
  // Synchronously pulls pending messages via HTTP (for catch-up or testing).
  bool PullPendingNow(std::vector<ClipboardHistoryEntry>& received_out,
                      std::string& error_out);

  // Pairing & device management (blocking network calls: call off UI/TSF thread).
  bool RegisterIfNeeded(const std::string& server_url,
                        const std::string& display_name,
                        std::string& error_out);
  bool CreateInvite(const std::string& server_url,
                    const std::string& display_name,
                    InviteInfo& out,
                    std::string& error_out);
  bool PollPairingRequests(const std::string& invite_id,
                           std::vector<PairingRequestInfo>& out,
                           std::string& error_out);
  bool ConfirmPairingRequest(const std::string& invite_id,
                             const std::string& request_id,
                             const std::string& join_payload,
                             std::string& error_out);
  bool JoinByUri(const std::string& pair_uri,
                 const std::string& display_name,
                 JoinSessionInfo& out,
                 std::string& error_out);
  // Serverless LAN pairing (no relay server required).
  bool CreateLanInvite(const std::string& display_name,
                       LanInviteInfo& out,
                       std::string& error_out);
  bool AcceptLanInvite(const std::string& invite_uri,
                       const std::string& display_name,
                       LanJoinResult& out,
                       std::string& error_out);
  bool InspectLanJoin(const std::string& join_uri,
                      LanJoinInfo& out,
                      std::string& error_out);
  bool ConfirmLanJoin(const std::string& join_uri,
                      std::string& confirm_uri,
                      std::string& error_out);
  bool FinishLanJoin(const std::string& confirm_uri,
                     std::string& error_out);
  bool PollJoinStatus(const std::string& attempt_json,
                      JoinPollResult& out,
                      std::string& error_out);
  bool RefreshDevices(std::string& error_out);
  bool GetDevices(std::vector<PeerInfo>& out, std::string& error_out);
  bool RevokeDevice(const std::string& target_device_id,
                    std::string& error_out);
  // Removes only the locally encrypted pairing/outbox state, then restarts
  // the service with a fresh identity. Rime dictionaries and user data are
  // not touched. The caller must confirm with the user first.
  bool ResetLocalState(std::string& error_out);
  std::string GetLastInviteId() const;

  static int64_t NowUnixMs();
  static std::string DefaultDisplayName();
  static bool ParsePairUri(const std::string& uri,
                           std::string& server_url,
                           std::string& invite_id,
                           std::string& invite_secret,
                           std::string& invite_payload);
  static std::string BuildPairUri(const std::string& server_url,
                                  const std::string& invite_id,
                                  const std::string& invite_secret,
                                  const std::string& invite_payload);

 private:
  static constexpr UINT WM_APP_WRITE_CLIPBOARD = WM_APP + 0x41;

  void Log(const std::string& message);
  void SetLastError(const std::string& error);
  bool PersistStateLocked();
  bool QueueClipboardSend(const std::string& text, std::string& error_out);
  bool FlushOutboxLocked(std::string& error_out);
  bool ExecutePreparedRequest(const json::Value& request_val,
                              HttpResponseData& response_out,
                              std::string& error_out);

  void WsWorkerLoop();
  void SendWorkerLoop();
  void DirectWorkerLoop();
  void ClipboardThreadMain();
  void EnsureDirectStartedLocked();
  void RefreshDirectStatusLocked();
  void StopDirect();
  void SyncGroupRosterIfOwner();
  void PollDirectEvents();

  void HandleWsActions(const json::Value& actions_val,
                       WinHttpWebSocket& ws,
                       bool& should_close_ws);
  void HandleEmittedClipboard(const json::Value& item_val);
  void PostRemoteClipboardWrite(const std::string& text);
  bool WriteClipboardTextOnListenerThread(const std::string& text);
  void OnClipboardUpdateMessage();

  static LRESULT CALLBACK ClipboardWndProc(HWND hwnd,
                                           UINT msg,
                                           WPARAM wParam,
                                           LPARAM lParam);

  CoreLoader core_;
  std::unique_ptr<DpapiStateStore> store_;

  std::mutex client_mutex_;
  RimeFlowClient* client_ = nullptr;

  std::mutex callback_mutex_;
  LogCallback log_cb_;
  ClipboardReceivedCallback clipboard_cb_;

  std::mutex error_mutex_;
  std::string last_error_;

  mutable std::mutex invite_mutex_;
  std::string last_invite_id_;

  std::mutex history_mutex_;
  std::deque<ClipboardHistoryEntry> history_;

  std::atomic<bool> running_{false};
  std::atomic<bool> reconnect_requested_{false};
  std::atomic<bool> flush_requested_{false};

  std::mutex ws_cv_mutex_;
  std::condition_variable ws_cv_;
  std::mutex active_ws_mutex_;
  WinHttpWebSocket* active_ws_ = nullptr;

  std::mutex send_mutex_;
  std::condition_variable send_cv_;
  std::deque<std::string> send_queue_;
  std::mutex outbox_mutex_;
  bool direct_running_ = false;
  size_t direct_peer_count_ = 0;
  std::string last_sent_roster_json_;

  std::mutex clip_write_mutex_;
  std::string pending_remote_write_;
  std::atomic<DWORD> last_remote_clipboard_seq_{0};
  std::atomic<DWORD> last_seen_clipboard_seq_{0};
  std::atomic<HWND> clip_hwnd_{nullptr};

  std::thread ws_thread_;
  std::thread send_thread_;
  std::thread direct_thread_;
  std::thread clipboard_thread_;
};

}  // namespace sync
}  // namespace rimeflow
