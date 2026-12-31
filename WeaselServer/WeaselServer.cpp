// WeaselServer.cpp : main source file for WeaselServer.exe
//
//	WTL MessageLoop 封装了消息循环. 实现了 getmessage/dispatchmessage....

#include "stdafx.h"
#include "resource.h"
#include "WeaselService.h"
#include <WeaselIPC.h>
#include <WeaselUI.h>
#include <RimeWithWeasel.h>
#include <WeaselUtility.h>
#include <winsparkle.h>
#include <functional>
#include <ShellScalingApi.h>
#include <WinUser.h>
#include <memory>
#include <atlstr.h>
#ifdef RIMEFLOW_BUILD
#include "RimeFlowSettingsWindow.h"
#include "RimeFlowTrayMenu.h"
#endif
#pragma comment(lib, "Shcore.lib")
CAppModule _Module;

#ifdef RIMEFLOW_BUILD
namespace {

struct StartupSettingsRoute {
  bool requested = false;
  rimeflow::settings::SettingsRoute route =
      rimeflow::settings::SettingsRoute::Appearance;
  UINT command_id = ID_RIMEFLOW_SETTINGS_CENTER;
};

std::wstring TrimCommandLineText(const wchar_t* raw) {
  std::wstring text = raw ? raw : L"";
  size_t start = 0;
  while (start < text.size() &&
         (text[start] == L' ' || text[start] == L'\t')) {
    ++start;
  }
  size_t end = text.size();
  while (end > start &&
         (text[end - 1] == L' ' || text[end - 1] == L'\t')) {
    --end;
  }
  return text.substr(start, end - start);
}

StartupSettingsRoute ParseStartupSettingsRoute(const wchar_t* raw) {
  StartupSettingsRoute result;
  const std::wstring command = TrimCommandLineText(raw);
  if (command.empty()) {
    return result;
  }
  auto equals = [&](const wchar_t* option) {
    return _wcsicmp(command.c_str(), option) == 0;
  };
  if (equals(L"/settings") || equals(L"/settings/appearance") ||
      equals(L"/settings/appearance/skins")) {
    result.requested = true;
    result.route = rimeflow::settings::SettingsRoute::Appearance;
    result.command_id = ID_RIMEFLOW_SETTINGS_APPEARANCE;
  } else if (equals(L"/settings/rules") || equals(L"/settings/app-rules")) {
    result.requested = true;
    result.route = rimeflow::settings::SettingsRoute::Rules;
    result.command_id = ID_RIMEFLOW_SETTINGS_RULES;
  } else if (equals(L"/settings/dictionaries") ||
             equals(L"/settings/dictionary")) {
    result.requested = true;
    result.route = rimeflow::settings::SettingsRoute::Dictionaries;
    result.command_id = ID_RIMEFLOW_SETTINGS_DICTIONARIES;
  } else if (equals(L"/settings/clipboard") ||
             equals(L"/settings/history")) {
    result.requested = true;
    result.route = rimeflow::settings::SettingsRoute::ClipboardHistory;
    result.command_id = ID_RIMEFLOW_SETTINGS_CLIPBOARD;
  } else if (equals(L"/settings/devices") ||
             equals(L"/settings/device")) {
    result.requested = true;
    result.route = rimeflow::settings::SettingsRoute::Devices;
    result.command_id = ID_RIMEFLOW_SETTINGS_DEVICES;
  }
  return result;
}

}  // namespace
#endif

int WINAPI _tWinMain(HINSTANCE hInstance,
                     HINSTANCE /*hPrevInstance*/,
                     LPTSTR lpstrCmdLine,
                     int nCmdShow) {
  LoadWeaselLogLevelFromRegistry();
  LANGID langId = get_language_id();
  SetThreadUILanguage(langId);
  SetThreadLocale(langId);

  if (!IsWindowsBlueOrLaterEx()) {
    CString info, cap;
    info.LoadStringW(IDS_STR_SYSTEM_VERSION_WARNING);
    cap.LoadStringW(IDS_STR_SYSTEM_VERSION_WARNING_CAPTION);
    MessageBoxExW(NULL, info, cap, MB_ICONERROR, langId);
    return 0;
  }
  SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

  // 防止服务进程开启输入法
  ImmDisableIME(-1);

  WCHAR user_name[20] = {0};
  DWORD size = _countof(user_name);
  GetUserName(user_name, &size);
  if (!_wcsicmp(user_name, L"SYSTEM")) {
    return 1;
  }

  HRESULT hRes = ::CoInitialize(NULL);
  // If you are running on NT 4.0 or higher you can use the following call
  // instead to make the EXE free threaded. This means that calls come in on a
  // random RPC thread.
  // HRESULT hRes = ::CoInitializeEx(NULL, COINIT_MULTITHREADED);
  ATLASSERT(SUCCEEDED(hRes));

  // this resolves ATL window thunking problem when Microsoft Layer for Unicode
  // (MSLU) is used
  ::DefWindowProc(NULL, 0, 0, 0L);

  AtlInitCommonControls(
      ICC_BAR_CLASSES);  // add flags to support other controls

  hRes = _Module.Init(NULL, hInstance);
  ATLASSERT(SUCCEEDED(hRes));

  if (!wcscmp(L"/userdir", lpstrCmdLine)) {
    CreateDirectory(WeaselUserDataPath().c_str(), NULL);
    WeaselServerApp::explore(WeaselUserDataPath());
    return 0;
  }
  if (!wcscmp(L"/weaseldir", lpstrCmdLine)) {
    WeaselServerApp::explore(WeaselServerApp::install_dir());
    return 0;
  }
  if (!wcscmp(L"/ascii", lpstrCmdLine) || !wcscmp(L"/nascii", lpstrCmdLine)) {
    weasel::Client client;
    bool ascii = !wcscmp(L"/ascii", lpstrCmdLine);
    if (client.Connect())  // try to connect to running server
    {
      if (ascii)
        client.TrayCommand(ID_WEASELTRAY_ENABLE_ASCII);
      else
        client.TrayCommand(ID_WEASELTRAY_DISABLE_ASCII);
    }
    return 0;
  }

  bool launching_settings_route = false;
#ifdef RIMEFLOW_BUILD
  const StartupSettingsRoute settings_route =
      ParseStartupSettingsRoute(lpstrCmdLine);
  if (settings_route.requested) {
    weasel::Client route_client;
    if (route_client.Connect()) {
      route_client.TrayCommand(settings_route.command_id);
      return 0;
    }
    rimeflow::settings::RequestOpenSettings(settings_route.route);
    launching_settings_route = true;
  }
#endif

  // command line option /q stops the running server
  if (!launching_settings_route) {
    bool quit = !wcscmp(L"/q", lpstrCmdLine) || !wcscmp(L"/quit", lpstrCmdLine);
    // restart if already running
    weasel::Client client;
    if (client.Connect())  // try to connect to running server
    {
      client.ShutdownServer();
      if (quit)
        return 0;
      int retry = 0;
      while (client.Connect() && retry < 10) {
        client.ShutdownServer();
        retry++;
        Sleep(50);
      }
      if (retry >= 10)
        return 0;
    } else if (quit)
      return 0;
  }

  bool check_updates = !wcscmp(L"/update", lpstrCmdLine);
  if (check_updates) {
    WeaselServerApp::check_update();
  }

  CreateDirectory(WeaselUserDataPath().c_str(), NULL);

  int nRet = 0;
  try {
    LOG(INFO) << "constructing WeaselServerApp";
    WeaselServerApp app;
    RegisterApplicationRestart(NULL, 0);
    LOG(INFO) << "starting WeaselServerApp";
    nRet = app.Run();
    LOG(INFO) << "WeaselServerApp::Run returned: " << nRet;
  } catch (DWORD error) {
    LOG(ERROR) << "WeaselServer failed with Win32 error: " << error;
    nRet = -1;
  } catch (const std::exception& ex) {
    LOG(ERROR) << "WeaselServer failed with exception: " << ex.what();
    nRet = -1;
  } catch (...) {
    LOG(ERROR) << "WeaselServer failed with unknown exception";
    nRet = -1;
  }

  _Module.Term();
  ::CoUninitialize();

  return nRet;
}
