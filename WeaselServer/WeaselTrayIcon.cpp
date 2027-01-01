#include "stdafx.h"
#include "WeaselTrayIcon.h"
#include <atlstr.h>

// nasty
#include <resource.h>
#ifdef RIMEFLOW_BUILD
#include <WeaselUtility.h>
#include "RimeFlowTrayMenu.h"
#include "RimeFlowSyncService.h"
#endif

static UINT mode_icon[] = {IDI_ZH, IDI_ZH, IDI_EN, IDI_RELOAD};
static const WCHAR* mode_label[] = {NULL, /*L"中文"*/ NULL, /*L"西文"*/ NULL,
                                    L"Under maintenance"};

WeaselTrayIcon::WeaselTrayIcon(weasel::UI& ui)
    : m_style(ui.style()),
      m_status(ui.status()),
      m_mode(INITIAL),
      m_schema_zhung_icon(),
      m_schema_ascii_icon(),
      m_disabled(false) {}

#ifdef RIMEFLOW_BUILD
void WeaselTrayIcon::SetSyncService(rimeflow::sync::SyncService* service) {
  m_sync_service = service;
}
#endif

void WeaselTrayIcon::CustomizeMenu(HMENU hMenu) {
#ifdef RIMEFLOW_BUILD
  if (!hMenu) {
    return;
  }
  const bool english = PRIMARYLANGID(get_language_id()) == LANG_ENGLISH;
  // Unified settings entries are inserted at the top so the existing default
  // (double-click) action opens the settings center while the old commands
  // remain reachable below.
  ::InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_CENTER,
                english ? L"RimeFlow Settings..." : L"行云笺设置…");
  ::InsertMenuW(hMenu, 1, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_APPEARANCE,
                english ? L"Appearance && skins" : L"外观与皮肤");
  ::InsertMenuW(hMenu, 2, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_RULES,
                english ? L"Input rules" : L"输入规则");
  ::InsertMenuW(hMenu, 3, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_DICTIONARIES,
                english ? L"Dictionaries" : L"词库管理");
  ::InsertMenuW(hMenu, 4, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_CLIPBOARD,
                english ? L"Clipboard history" : L"剪贴板历史");
  ::InsertMenuW(hMenu, 5, MF_BYPOSITION | MF_STRING,
                ID_RIMEFLOW_SETTINGS_DEVICES,
                english ? L"Devices" : L"设备管理");
  ::InsertMenuW(hMenu, 6, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
  // The legacy settings command now opens the same unified window; remove it
  // so the tray menu does not show two settings entries.
  for (int index = ::GetMenuItemCount(hMenu) - 1; index >= 0; --index) {
    if (::GetMenuItemID(hMenu, index) == ID_WEASELTRAY_SETTINGS) {
      ::DeleteMenu(hMenu, index, MF_BYPOSITION);
    }
  }

  if (!m_sync_service) {
    return;
  }
  const auto status = m_sync_service->GetStatus();
  HMENU subMenu = ::CreatePopupMenu();
  if (!subMenu) {
    return;
  }

  std::wstring statusLabel;
  if (!status.core_loaded) {
    statusLabel = english ? L"Status: Sync core missing" : L"状态：同步核心未安装";
  } else if (status.fatal_auth_error) {
    statusLabel = english ? L"Status: Unauthorized" : L"状态：设备未授权";
  } else if (status.device_id.empty()) {
    statusLabel = english ? L"Status: Not paired" : L"状态：未配对";
  } else if (!status.sync_clipboard) {
    statusLabel = english ? L"Status: Clipboard sync off" : L"状态：剪贴板同步已关闭";
  } else if (status.phase == "ready") {
    statusLabel = english
                      ? (L"Status: Connected (" +
                         std::to_wstring(status.peer_count) + L" peers)")
                      : (L"状态：已连接（" +
                         std::to_wstring(status.peer_count) + L" 台设备）");
  } else {
    statusLabel = english ? L"Status: Reconnecting" : L"状态：连接中 / 断开";
  }
  if (status.pending_outbox_count > 0) {
    statusLabel += L" · ";
    statusLabel += std::to_wstring(status.pending_outbox_count);
    statusLabel += english ? L" pending" : L" 条待发送";
  }

  ::AppendMenuW(subMenu, MF_STRING | MF_GRAYED | MF_DISABLED,
                ID_RIMEFLOW_SYNC_STATUS, statusLabel.c_str());
  ::AppendMenuW(subMenu, MF_SEPARATOR, 0, nullptr);
  const UINT toggleFlags =
      status.core_loaded ? MF_STRING : (MF_STRING | MF_GRAYED);
  const UINT autoWriteFlags =
      status.sync_clipboard ? toggleFlags : (toggleFlags | MF_GRAYED);
  const UINT reconnectFlags =
      status.sync_clipboard && !status.fatal_auth_error
          ? toggleFlags
          : (toggleFlags | MF_GRAYED);
  ::AppendMenuW(subMenu, toggleFlags, ID_RIMEFLOW_ADD_DEVICE,
                english ? L"Add device (create invitation)..."
                        : L"添加设备（创建配对邀请）...");
  ::AppendMenuW(subMenu, toggleFlags, ID_RIMEFLOW_JOIN_DEVICE,
                english ? L"Join with pairing link..."
                        : L"通过配对链接加入...");
  ::AppendMenuW(subMenu, toggleFlags, ID_RIMEFLOW_SYNC_CENTER,
                english ? L"Devices & clipboard history..."
                        : L"设备与剪贴板历史...");
  ::AppendMenuW(subMenu, MF_SEPARATOR, 0, nullptr);
  ::AppendMenuW(
      subMenu,
      toggleFlags | (status.sync_clipboard ? MF_CHECKED : MF_UNCHECKED),
      ID_RIMEFLOW_SYNC_TOGGLE,
      english ? L"Enable clipboard sync" : L"启用剪贴板同步");
  ::AppendMenuW(
      subMenu,
      autoWriteFlags | (status.auto_write ? MF_CHECKED : MF_UNCHECKED),
      ID_RIMEFLOW_AUTO_WRITE_TOGGLE,
      english ? L"Auto-write system clipboard" : L"自动写入系统剪贴板");
  ::AppendMenuW(subMenu, reconnectFlags, ID_RIMEFLOW_SYNC_RECONNECT,
                english ? L"Reconnect now" : L"立即重连");

  ::AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
  if (!::AppendMenuW(hMenu, MF_POPUP | MF_STRING,
                     reinterpret_cast<UINT_PTR>(subMenu),
                     english ? L"RimeFlow Sync" : L"RimeFlow 同步")) {
    ::DestroyMenu(subMenu);
  }
  ::AppendMenuW(hMenu, MF_STRING, ID_RIMEFLOW_APP_RULES,
                english ? L"Application rules..." : L"按应用输入规则...");
#endif
}

BOOL WeaselTrayIcon::Create(HWND hTargetWnd) {
  HMODULE hModule = GetModuleHandle(NULL);
  CIcon icon;
  icon.LoadIconW(IDI_ZH);
  BOOL bRet =
      CSystemTray::Create(hModule, NULL, WM_WEASEL_TRAY_NOTIFY,
                          get_weasel_ime_name().c_str(), icon, IDR_MENU_POPUP);
  if (hTargetWnd) {
    SetTargetWnd(hTargetWnd);
  }
  if (!m_style.display_tray_icon) {
    RemoveIcon();
  } else {
    AddIcon();
  }
  return bRet;
}

void WeaselTrayIcon::RequestRefresh() {
  std::lock_guard<std::mutex> lock(m_state_mutex);
  if (!m_refresh_enabled) {
    return;
  }
  m_pending_state = WeaselTrayIconState::From(m_style, m_status);
  if (m_refresh_pending) {
    return;
  }
  m_refresh_pending = true;
  if (!::PostMessage(GetTargetWnd(), WM_WEASEL_SERVICE_NOTIFY, 0, 0)) {
    m_refresh_pending = false;
  }
}

void WeaselTrayIcon::ApplyRefresh() {
  WeaselTrayIconState state;
  {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    if (!m_refresh_pending || !m_refresh_enabled) {
      return;
    }
    state = m_pending_state;
    m_refresh_pending = false;
    m_refresh_in_progress = true;
  }
  Refresh(state);
  {
    std::lock_guard<std::mutex> lock(m_state_mutex);
    m_refresh_in_progress = false;
  }
  m_state_cv.notify_all();
}

void WeaselTrayIcon::DisableRefresh() {
  std::unique_lock<std::mutex> lock(m_state_mutex);
  m_refresh_enabled = false;
  m_refresh_pending = false;
  m_state_cv.wait(lock, [this] { return !m_refresh_in_progress; });
}

void WeaselTrayIcon::Refresh(const WeaselTrayIconState& state) {
  if (!state.display_tray_icon &&
      !state.disabled)  // display notification when deploying
  {
    if (m_mode != INITIAL) {
      RemoveIcon();
      m_mode = INITIAL;
    }
    m_disabled = false;
    return;
  }
  WeaselTrayMode mode = state.disabled     ? DISABLED
                        : state.ascii_mode ? ASCII
                                           : ZHUNG;
  /* change icon, when
          1,mode changed
          2,icon changed
          3,both m_schema_zhung_icon and state.current_zhung_icon empty(for
     initialize) 4,both m_schema_ascii_icon and state.current_ascii_icon
     empty(for initialize)
  */
  if (mode != m_mode || m_schema_zhung_icon != state.current_zhung_icon ||
      (m_schema_zhung_icon.empty() && state.current_zhung_icon.empty()) ||
      m_schema_ascii_icon != state.current_ascii_icon ||
      (m_schema_ascii_icon.empty() && state.current_ascii_icon.empty())) {
    ShowIcon();
    m_mode = mode;
    m_schema_zhung_icon = state.current_zhung_icon;
    m_schema_ascii_icon = state.current_ascii_icon;
    if (mode == ASCII) {
      if (m_schema_ascii_icon.empty())
        SetIcon(mode_icon[mode]);
      else
        SetIcon(m_schema_ascii_icon.c_str());
    } else if (mode == ZHUNG) {
      if (m_schema_zhung_icon.empty())
        SetIcon(mode_icon[mode]);
      else
        SetIcon(m_schema_zhung_icon.c_str());
    } else
      SetIcon(mode_icon[mode]);

    if (mode_label[mode] && m_disabled == false) {
      CString info;
      info.LoadStringW(IDS_STR_UNDER_MAINTENANCE);
      ShowBalloon(info, get_weasel_ime_name().c_str());
      m_disabled = true;
    }
    if (m_mode != DISABLED)
      m_disabled = false;
  } else if (!Visible()) {
    ShowIcon();
  }
}
