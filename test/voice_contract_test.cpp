#include <cassert>
#include <iostream>

#include "../include/RimeFlowVoiceContract.h"

int main() {
  using rimeflow::voice::EventKind;
  using rimeflow::voice::GateResult;
  using rimeflow::voice::IsRetryable;
  using rimeflow::voice::ProviderErrorCode;
  using rimeflow::voice::ProviderEvent;
  using rimeflow::voice::SessionGuard;

  assert(IsRetryable(ProviderErrorCode::kTimeout));
  assert(!IsRetryable(ProviderErrorCode::kAuthentication));

  SessionGuard guard(10);
  assert(guard.Accept({9, EventKind::kPartial, ProviderErrorCode::kNone, "old"}) ==
         GateResult::kStaleSession);
  assert(guard.Accept({10, EventKind::kPartial, ProviderErrorCode::kNone, "hi"}) ==
         GateResult::kAccepted);
  assert(guard.Accept({10, EventKind::kFinal, ProviderErrorCode::kNone, "hello"}) ==
         GateResult::kAccepted);
  assert(guard.Accept({10, EventKind::kFinal, ProviderErrorCode::kNone, "dup"}) ==
         GateResult::kInactiveSession);
  assert(guard.Accept({10, EventKind::kClosed, ProviderErrorCode::kNone, ""}) ==
         GateResult::kAccepted);
  assert(guard.Accept({10, EventKind::kClosed, ProviderErrorCode::kNone, ""}) ==
         GateResult::kInactiveSession);

  SessionGuard cancelled(11);
  cancelled.Cancel();
  assert(cancelled.Accept({11, EventKind::kPartial, ProviderErrorCode::kNone, "late"}) ==
         GateResult::kInactiveSession);
  assert(cancelled.Accept({11, EventKind::kClosed, ProviderErrorCode::kNone, ""}) ==
         GateResult::kAccepted);

  std::cout << "PASS: Windows voice contract tests passed\n";
  return 0;
}
