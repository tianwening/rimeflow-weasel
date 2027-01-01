#pragma once

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <string>

#include "RimeFlowJson.h"

struct RimeFlowClient;

namespace rimeflow {
namespace sync {

class CoreLoader {
 public:
  using FnAbiVersion = uint32_t(__cdecl*)();
  using FnVersion = const char*(__cdecl*)();
  using FnFreeString = void(__cdecl*)(char*);
  using FnGenerateIdentity = char*(__cdecl*)(const char*, const char*);

  using FnClientNew = RimeFlowClient*(__cdecl*)(const char*);
  using FnClientFree = void(__cdecl*)(RimeFlowClient*);
  using FnClientExportState = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientStatus = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientSetOptions = char*(__cdecl*)(RimeFlowClient*, int32_t, int32_t);
  using FnClientStart = char*(__cdecl*)(RimeFlowClient*);
  using FnClientStop = char*(__cdecl*)(RimeFlowClient*);
  using FnClientWsDisconnected = char*(__cdecl*)(RimeFlowClient*);
  using FnClientHandleWsFrame = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);
  using FnClientWsAckFrame = char*(__cdecl*)(const RimeFlowClient*, uint64_t);
  using FnClientWsPendingFrame = char*(__cdecl*)(const RimeFlowClient*, uint64_t, uint32_t);
  using FnClientWsPingFrame = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientHandleHttpError = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*);
  using FnClientRecordRemoteWrite = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);
  using FnClientPrepareClipboardSend = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t, const char*);
  using FnClientQueueClipboardSend = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t, const char*);
  using FnClientPrepareOutboxFlush = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientApplyOutboxResponse = char*(__cdecl*)(RimeFlowClient*, const char*, uint16_t, const char*);

  using FnClientPrepareRegister = char*(__cdecl*)(RimeFlowClient*, const char*, const char*, const char*);
  using FnClientApplyRegister = char*(__cdecl*)(RimeFlowClient*, const char*, uint16_t, const char*);
  using FnClientPrepareCreateInvite = char*(__cdecl*)(const RimeFlowClient*, int64_t, int64_t);
  using FnClientPrepareGetInvite = char*(__cdecl*)(const RimeFlowClient*, const char*);
  using FnClientPrepareJoinInvite = char*(__cdecl*)(RimeFlowClient*, const char*, const char*, const char*, const char*, const char*, int64_t);
  using FnClientApplyJoin = char*(__cdecl*)(const RimeFlowClient*, const char*, const char*, uint16_t, const char*);
  using FnClientPreparePollJoinStatus = char*(__cdecl*)(const RimeFlowClient*, const char*);
  using FnClientApplyJoinStatus = char*(__cdecl*)(RimeFlowClient*, const char*, uint16_t, const char*);
  using FnClientPrepareListPairingRequests = char*(__cdecl*)(const RimeFlowClient*, const char*);
  using FnClientParsePairingRequests = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*);
  using FnClientPrepareConfirmRequest = char*(__cdecl*)(const RimeFlowClient*, const char*, const char*, const char*, int64_t);
  using FnClientInitLocalOwner = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);
  using FnClientCreateLanInvite = char*(__cdecl*)(RimeFlowClient*, int64_t, int64_t);
  using FnClientAcceptLanInvite = char*(__cdecl*)(RimeFlowClient*, const char*, const char*, int64_t);
  using FnClientInspectLanJoin = char*(__cdecl*)(const RimeFlowClient*, const char*);
  using FnClientConfirmLanJoin = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);
  using FnClientFinishLanJoin = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);

  using FnClientPrepareListDevices = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientApplyDevices = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*);
  using FnClientPrepareRevokeDevice = char*(__cdecl*)(const RimeFlowClient*, const char*);
  using FnClientApplyRevoke = char*(__cdecl*)(RimeFlowClient*, const char*, uint16_t, const char*);

  using FnClientPreparePending = char*(__cdecl*)(const RimeFlowClient*, uint32_t);
  using FnClientProcessPending = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*, int64_t);
  using FnClientPrepareAck = char*(__cdecl*)(const RimeFlowClient*, uint64_t);
  using FnClientApplyAck = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*);
  using FnClientPrepareSyncStatus = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientApplySyncStatus = char*(__cdecl*)(RimeFlowClient*, uint16_t, const char*);
  using FnClientIssueGroupRoster = char*(__cdecl*)(RimeFlowClient*, int64_t);
  using FnClientApplyGroupRoster = char*(__cdecl*)(RimeFlowClient*, const char*);
  using FnClientPrepareGroupRosterSend = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t);
  using FnClientDirectStart = char*(__cdecl*)(RimeFlowClient*, int32_t, int32_t);
  using FnClientDirectStop = char*(__cdecl*)(RimeFlowClient*);
  using FnClientDirectStatus = char*(__cdecl*)(const RimeFlowClient*);
  using FnClientDirectPollEvents = char*(__cdecl*)(const RimeFlowClient*, uint32_t);
  using FnClientDirectConnect = char*(__cdecl*)(const RimeFlowClient*, const char*, const char*, int32_t);
  using FnClientDirectDispatchClipboard = char*(__cdecl*)(RimeFlowClient*, const char*, int64_t, const char*);

  CoreLoader() = default;
  ~CoreLoader() { Unload(); }

  CoreLoader(const CoreLoader&) = delete;
  CoreLoader& operator=(const CoreLoader&) = delete;

  bool Load(const std::filesystem::path& explicit_path = {}) {
    Unload();
    std::filesystem::path candidate = explicit_path;
    if (candidate.empty()) {
      wchar_t env_path[MAX_PATH] = {0};
      DWORD env_len = GetEnvironmentVariableW(L"RIMEFLOW_SYNC_CORE_DLL", env_path, _countof(env_path));
      if (env_len > 0 && env_len < _countof(env_path)) {
        candidate = env_path;
      }
    }
    if (candidate.empty()) {
      wchar_t exe_path[MAX_PATH] = {0};
      if (GetModuleFileNameW(NULL, exe_path, _countof(exe_path)) > 0) {
        candidate = std::filesystem::path(exe_path).remove_filename() / L"rimeflow_sync_core.dll";
      }
    }
    if (!candidate.empty() && std::filesystem::exists(candidate)) {
      module_ = LoadLibraryW(candidate.c_str());
    }
    if (!module_) {
      module_ = LoadLibraryW(L"rimeflow_sync_core.dll");
    }
    if (!module_) {
      last_error_ = "rimeflow_sync_core.dll not found";
      return false;
    }

    if (!BindSymbols()) {
      Unload();
      return false;
    }
    if (abi_version() != 1) {
      last_error_ = "unsupported rimeflow_sync_core ABI version";
      Unload();
      return false;
    }
    const char* ver = version();
    version_str_ = ver ? ver : "";
    return true;
  }

  void Unload() {
    if (module_) {
      FreeLibrary(module_);
      module_ = nullptr;
    }
    loaded_ = false;
  }

  bool IsLoaded() const { return loaded_ && module_ != nullptr; }
  const std::string& last_error() const { return last_error_; }
  const std::string& core_version() const { return version_str_; }

  bool TakeJson(char* raw, json::Value& out, std::string& error_out) const {
    if (!raw) {
      error_out = "null_ffi_response";
      return false;
    }
    std::string text(raw);
    free_string(raw);
    if (!json::Value::parse(text, out) || !out.is_object()) {
      error_out = "invalid_ffi_json";
      return false;
    }
    if (!out.get_bool("ok", false)) {
      error_out = out.get_string("error", "ffi_error");
      return false;
    }
    return true;
  }

  FnAbiVersion abi_version = nullptr;
  FnVersion version = nullptr;
  FnFreeString free_string = nullptr;
  FnGenerateIdentity generate_identity = nullptr;

  FnClientNew client_new = nullptr;
  FnClientFree client_free = nullptr;
  FnClientExportState client_export_state = nullptr;
  FnClientStatus client_status = nullptr;
  FnClientSetOptions client_set_options = nullptr;
  FnClientStart client_start = nullptr;
  FnClientStop client_stop = nullptr;
  FnClientWsDisconnected client_ws_disconnected = nullptr;
  FnClientHandleWsFrame client_handle_ws_frame = nullptr;
  FnClientWsAckFrame client_ws_ack_frame = nullptr;
  FnClientWsPendingFrame client_ws_pending_frame = nullptr;
  FnClientWsPingFrame client_ws_ping_frame = nullptr;
  FnClientHandleHttpError client_handle_http_error = nullptr;
  FnClientRecordRemoteWrite client_record_remote_write = nullptr;
  FnClientPrepareClipboardSend client_prepare_clipboard_send = nullptr;
  FnClientQueueClipboardSend client_queue_clipboard_send = nullptr;
  FnClientPrepareOutboxFlush client_prepare_outbox_flush = nullptr;
  FnClientApplyOutboxResponse client_apply_outbox_response = nullptr;

  FnClientPrepareRegister client_prepare_register = nullptr;
  FnClientApplyRegister client_apply_register = nullptr;
  FnClientPrepareCreateInvite client_prepare_create_invite = nullptr;
  FnClientPrepareGetInvite client_prepare_get_invite = nullptr;
  FnClientPrepareJoinInvite client_prepare_join_invite = nullptr;
  FnClientApplyJoin client_apply_join = nullptr;
  FnClientPreparePollJoinStatus client_prepare_poll_join_status = nullptr;
  FnClientApplyJoinStatus client_apply_join_status = nullptr;
  FnClientPrepareListPairingRequests client_prepare_list_pairing_requests = nullptr;
  FnClientParsePairingRequests client_parse_pairing_requests = nullptr;
  FnClientPrepareConfirmRequest client_prepare_confirm_request = nullptr;
  FnClientInitLocalOwner client_init_local_owner = nullptr;
  FnClientCreateLanInvite client_create_lan_invite = nullptr;
  FnClientAcceptLanInvite client_accept_lan_invite = nullptr;
  FnClientInspectLanJoin client_inspect_lan_join = nullptr;
  FnClientConfirmLanJoin client_confirm_lan_join = nullptr;
  FnClientFinishLanJoin client_finish_lan_join = nullptr;

  FnClientPrepareListDevices client_prepare_list_devices = nullptr;
  FnClientApplyDevices client_apply_devices = nullptr;
  FnClientPrepareRevokeDevice client_prepare_revoke_device = nullptr;
  FnClientApplyRevoke client_apply_revoke = nullptr;

  FnClientPreparePending client_prepare_pending = nullptr;
  FnClientProcessPending client_process_pending = nullptr;
  FnClientPrepareAck client_prepare_ack = nullptr;
  FnClientApplyAck client_apply_ack = nullptr;
  FnClientPrepareSyncStatus client_prepare_sync_status = nullptr;
  FnClientApplySyncStatus client_apply_sync_status = nullptr;
  FnClientIssueGroupRoster client_issue_group_roster = nullptr;
  FnClientApplyGroupRoster client_apply_group_roster = nullptr;
  FnClientPrepareGroupRosterSend client_prepare_group_roster_send = nullptr;
  FnClientDirectStart client_direct_start = nullptr;
  FnClientDirectStop client_direct_stop = nullptr;
  FnClientDirectStatus client_direct_status = nullptr;
  FnClientDirectPollEvents client_direct_poll_events = nullptr;
  FnClientDirectConnect client_direct_connect = nullptr;
  FnClientDirectDispatchClipboard client_direct_dispatch_clipboard = nullptr;

 private:
  template <typename T>
  bool Bind(T& target, const char* name) {
    FARPROC proc = GetProcAddress(module_, name);
    if (!proc) {
      last_error_ = std::string("missing symbol: ") + name;
      return false;
    }
    target = reinterpret_cast<T>(proc);
    return true;
  }

  bool BindSymbols() {
    bool ok =
        Bind(abi_version, "rimeflow_core_abi_version") &&
        Bind(version, "rimeflow_core_version") &&
        Bind(free_string, "rimeflow_core_free_string") &&
        Bind(generate_identity, "rimeflow_core_generate_identity") &&
        Bind(client_new, "rimeflow_client_new") &&
        Bind(client_free, "rimeflow_client_free") &&
        Bind(client_export_state, "rimeflow_client_export_state") &&
        Bind(client_status, "rimeflow_client_status") &&
        Bind(client_set_options, "rimeflow_client_set_options") &&
        Bind(client_start, "rimeflow_client_start") &&
        Bind(client_stop, "rimeflow_client_stop") &&
        Bind(client_ws_disconnected, "rimeflow_client_ws_disconnected") &&
        Bind(client_handle_ws_frame, "rimeflow_client_handle_ws_frame") &&
        Bind(client_ws_ack_frame, "rimeflow_client_ws_ack_frame") &&
        Bind(client_ws_pending_frame, "rimeflow_client_ws_pending_frame") &&
        Bind(client_ws_ping_frame, "rimeflow_client_ws_ping_frame") &&
        Bind(client_handle_http_error, "rimeflow_client_handle_http_error") &&
        Bind(client_record_remote_write, "rimeflow_client_record_remote_write") &&
        Bind(client_prepare_clipboard_send, "rimeflow_client_prepare_clipboard_send") &&
        Bind(client_queue_clipboard_send, "rimeflow_client_queue_clipboard_send") &&
        Bind(client_prepare_outbox_flush, "rimeflow_client_prepare_outbox_flush") &&
        Bind(client_apply_outbox_response, "rimeflow_client_apply_outbox_response") &&
        Bind(client_prepare_register, "rimeflow_client_prepare_register") &&
        Bind(client_apply_register, "rimeflow_client_apply_register") &&
        Bind(client_prepare_create_invite, "rimeflow_client_prepare_create_invite") &&
        Bind(client_prepare_get_invite, "rimeflow_client_prepare_get_invite") &&
        Bind(client_prepare_join_invite, "rimeflow_client_prepare_join_invite") &&
        Bind(client_apply_join, "rimeflow_client_apply_join") &&
        Bind(client_prepare_poll_join_status, "rimeflow_client_prepare_poll_join_status") &&
        Bind(client_apply_join_status, "rimeflow_client_apply_join_status") &&
        Bind(client_prepare_list_pairing_requests, "rimeflow_client_prepare_list_pairing_requests") &&
        Bind(client_parse_pairing_requests, "rimeflow_client_parse_pairing_requests") &&
        Bind(client_prepare_confirm_request, "rimeflow_client_prepare_confirm_request") &&
        Bind(client_init_local_owner, "rimeflow_client_init_local_owner") &&
        Bind(client_create_lan_invite, "rimeflow_client_create_lan_invite") &&
        Bind(client_accept_lan_invite, "rimeflow_client_accept_lan_invite") &&
        Bind(client_inspect_lan_join, "rimeflow_client_inspect_lan_join") &&
        Bind(client_confirm_lan_join, "rimeflow_client_confirm_lan_join") &&
        Bind(client_finish_lan_join, "rimeflow_client_finish_lan_join") &&
        Bind(client_prepare_list_devices, "rimeflow_client_prepare_list_devices") &&
        Bind(client_apply_devices, "rimeflow_client_apply_devices") &&
        Bind(client_prepare_revoke_device, "rimeflow_client_prepare_revoke_device") &&
        Bind(client_apply_revoke, "rimeflow_client_apply_revoke") &&
        Bind(client_prepare_pending, "rimeflow_client_prepare_pending") &&
        Bind(client_process_pending, "rimeflow_client_process_pending") &&
        Bind(client_prepare_ack, "rimeflow_client_prepare_ack") &&
        Bind(client_apply_ack, "rimeflow_client_apply_ack") &&
        Bind(client_prepare_sync_status, "rimeflow_client_prepare_sync_status") &&
        Bind(client_apply_sync_status, "rimeflow_client_apply_sync_status") &&
        Bind(client_issue_group_roster, "rimeflow_client_issue_group_roster") &&
        Bind(client_apply_group_roster, "rimeflow_client_apply_group_roster") &&
        Bind(client_prepare_group_roster_send, "rimeflow_client_prepare_group_roster_send") &&
        Bind(client_direct_start, "rimeflow_client_direct_start") &&
        Bind(client_direct_stop, "rimeflow_client_direct_stop") &&
        Bind(client_direct_status, "rimeflow_client_direct_status") &&
        Bind(client_direct_poll_events, "rimeflow_client_direct_poll_events") &&
        Bind(client_direct_connect, "rimeflow_client_direct_connect") &&
        Bind(client_direct_dispatch_clipboard, "rimeflow_client_direct_dispatch_clipboard");
    loaded_ = ok;
    return ok;
  }

  HMODULE module_ = nullptr;
  bool loaded_ = false;
  std::string last_error_;
  std::string version_str_;
};

}  // namespace sync
}  // namespace rimeflow
