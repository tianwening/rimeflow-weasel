#include "stdafx.h"
#include "WeaselServerApp.h"
#ifdef RIMEFLOW_BUILD
#include "RimeFlowTrayMenu.h"
#include "RimeFlowSettingsWindow.h"
#include "RimeFlowSyncDialogs.h"
#endif
#include <filesystem>

WeaselServerApp::WeaselServerApp()
    : m_handler(std::make_unique<RimeWithWeaselHandler>(&m_ui)),
      tray_icon(m_ui) {
  // m_handler.reset(new RimeWithWeaselHandler(&m_ui));
  LOG(INFO) << "WeaselServerApp constructed";
  m_server.SetRequestHandler(m_handler.get());
#ifdef RIMEFLOW_BUILD
  tray_icon.SetSyncService(&m_sync_service);
#endif
  SetupMenuHandlers();
}

WeaselServerApp::~WeaselServerApp() {
#ifdef RIMEFLOW_BUILD
  tray_icon.SetSyncService(nullptr);
  m_sync_service.Stop();
#endif
}

int WeaselServerApp::Run() {
  LOG(INFO) << "starting IPC server window";
  if (!m_server.Start()) {
    LOG(ERROR) << "failed to start IPC server window";
    return -1;
  }
  LOG(INFO) << "IPC server window started";

  // win_sparkle_set_appcast_url("http://localhost:8000/weasel/update/appcast.xml");
#ifdef RIMEFLOW_BUILD
  if (!rimeflow::update::ConfigureWinSparkle()) {
    LOG(ERROR) << "failed to configure RimeFlow WinSparkle EdDSA key";
  } else {
    win_sparkle_init();
  }
#else
  win_sparkle_set_registry_path(WEASEL_UPDATES_KEY);
  if (GetThreadUILanguage() ==
      MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL))
    win_sparkle_set_lang("zh-TW");
  else if (GetThreadUILanguage() ==
           MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED))
    win_sparkle_set_lang("zh-CN");
  else
    win_sparkle_set_lang("en");
  win_sparkle_init();
#endif
  LOG(INFO) << "creating candidate UI";
  if (!m_ui.Create(m_server.GetHWnd())) {
    LOG(ERROR) << "failed to create candidate UI";
    return -1;
  }
  LOG(INFO) << "candidate UI created";

  LOG(INFO) << "initializing Rime handler";
  m_handler->Initialize();
  LOG(INFO) << "Rime handler initialized";
  m_handler->OnUpdateUI([this]() { tray_icon.RequestRefresh(); });

  LOG(INFO) << "creating tray icon";
  if (!tray_icon.Create(m_server.GetHWnd()))
    LOG(ERROR) << "failed to create tray icon";
  else
    LOG(INFO) << "tray icon created";
  m_server.SetTrayRefreshCallback([this]() { tray_icon.ApplyRefresh(); });
  tray_icon.RequestRefresh();

#ifdef RIMEFLOW_BUILD
  m_sync_service.SetLogCallback(
      [](const std::string& message) { LOG(INFO) << message; });
  if (!m_sync_service.Start()) {
    LOG(WARNING) << "RimeFlow sync service unavailable: "
                 << m_sync_service.GetStatus().last_error;
  }
  if (!rimeflow::settings::InitializeSettingsPortal(&m_sync_service,
                                                    GetModuleHandleW(nullptr))) {
    LOG(ERROR) << "failed to initialize RimeFlow settings portal";
  }
#endif

  LOG(INFO) << "entering IPC message loop";
  int ret = m_server.Run();
  LOG(INFO) << "IPC message loop returned: " << ret;

#ifdef RIMEFLOW_BUILD
  rimeflow::settings::ShutdownSettingsPortal();
  tray_icon.SetSyncService(nullptr);
  m_sync_service.Stop();
#endif

  tray_icon.DisableRefresh();
  m_handler->Finalize();
  m_ui.Destroy();
  tray_icon.RemoveIcon();
  win_sparkle_cleanup();

  return ret;
}

void WeaselServerApp::SetupMenuHandlers() {
  std::filesystem::path dir = install_dir();
  m_server.AddMenuHandler(ID_WEASELTRAY_QUIT,
                          [this] { return m_server.Stop() == 0; });
  m_server.AddMenuHandler(ID_WEASELTRAY_DEPLOY,
                          std::bind(execute, dir / L"WeaselDeployer.exe",
                                    std::wstring(L"/deploy")));
  m_server.AddMenuHandler(ID_WEASELTRAY_SETTINGS, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Appearance);
  });
  m_server.AddMenuHandler(
      ID_WEASELTRAY_DICT_MANAGEMENT,
      std::bind(execute, dir / L"WeaselDeployer.exe", std::wstring(L"/dict")));
  m_server.AddMenuHandler(
      ID_WEASELTRAY_SYNC,
      std::bind(execute, dir / L"WeaselDeployer.exe", std::wstring(L"/sync")));
  m_server.AddMenuHandler(ID_WEASELTRAY_WIKI,
                          std::bind(open, L"https://rime.im/docs/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_HOMEPAGE,
                          std::bind(open, L"https://rime.im/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_FORUM,
                          std::bind(open, L"https://rime.im/discuss/"));
  m_server.AddMenuHandler(ID_WEASELTRAY_CHECKUPDATE, check_update);
  m_server.AddMenuHandler(ID_WEASELTRAY_INSTALLDIR, std::bind(explore, dir));
  m_server.AddMenuHandler(ID_WEASELTRAY_USERCONFIG,
                          std::bind(explore, WeaselUserDataPath()));
  m_server.AddMenuHandler(ID_WEASELTRAY_LOGDIR,
                          std::bind(explore, WeaselLogPath()));
#ifdef RIMEFLOW_BUILD
  m_server.AddMenuHandler(ID_RIMEFLOW_SYNC_TOGGLE, [this] {
    const auto status = m_sync_service.GetStatus();
    if (!status.core_loaded) {
      return false;
    }
    return m_sync_service.SetSyncClipboard(!status.sync_clipboard);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_AUTO_WRITE_TOGGLE, [this] {
    const auto status = m_sync_service.GetStatus();
    if (!status.core_loaded || !status.sync_clipboard) {
      return false;
    }
    return m_sync_service.SetAutoWrite(!status.auto_write);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SYNC_RECONNECT, [this] {
    const auto status = m_sync_service.GetStatus();
    if (!status.core_loaded || !status.sync_clipboard ||
        status.fatal_auth_error) {
      return false;
    }
    m_sync_service.TriggerReconnect();
    return true;
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_ADD_DEVICE, [this] {
    if (!m_sync_service.IsCoreLoaded()) {
      return false;
    }
    RimeFlowSyncUi::ShowInviteDialog(m_sync_service, m_server.GetHWnd());
    return true;
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_JOIN_DEVICE, [this] {
    if (!m_sync_service.IsCoreLoaded()) {
      return false;
    }
    RimeFlowSyncUi::ShowJoinDialog(m_sync_service, m_server.GetHWnd());
    return true;
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SYNC_CENTER, [this] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::ClipboardHistory);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_APP_RULES, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Rules);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_CENTER, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Appearance);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_APPEARANCE, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Appearance);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_RULES, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Rules);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_DICTIONARIES, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Dictionaries);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_CLIPBOARD, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::ClipboardHistory);
  });
  m_server.AddMenuHandler(ID_RIMEFLOW_SETTINGS_DEVICES, [] {
    return rimeflow::settings::RequestOpenSettings(
        rimeflow::settings::SettingsRoute::Devices);
  });
#endif
}
