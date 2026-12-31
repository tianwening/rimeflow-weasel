#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

namespace rimeflow {
namespace sync {
class SyncService;
}

namespace settings {

enum class SettingsRoute {
  Home = 0,
  Appearance,
  Rules,
  Dictionaries,
  ClipboardHistory,
  Devices,
};

// Creates the hidden UI-thread portal used by tray and Start Menu routes.
// Must be called on the server UI thread.
bool InitializeSettingsPortal(sync::SyncService* service, HINSTANCE instance);
void ShutdownSettingsPortal();

// Safe from any thread while the server is running. The request is marshalled
// to the UI thread and focuses the existing settings window.
bool RequestOpenSettings(SettingsRoute route);

// UI-thread direct entry used for startup routes and internal buttons.
bool ShowSettingsCenter(SettingsRoute route);

}  // namespace settings
}  // namespace rimeflow

#endif  // RIMEFLOW_BUILD
