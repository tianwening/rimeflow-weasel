#pragma once

#ifdef RIMEFLOW_BUILD

#include <windows.h>

namespace rimeflow {
namespace sync {
class SyncService;
}
}  // namespace rimeflow

class RimeFlowSyncUi {
 public:
  static void ShowInviteDialog(rimeflow::sync::SyncService& service,
                               HWND parent);
  static void ShowJoinDialog(rimeflow::sync::SyncService& service,
                             HWND parent);
  static void ShowSyncCenterDialog(rimeflow::sync::SyncService& service,
                                   HWND parent);
};

#endif  // RIMEFLOW_BUILD
