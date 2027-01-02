#ifndef RIMEFLOW_VOICE_CONTRACT_H
#define RIMEFLOW_VOICE_CONTRACT_H

#include <cstdint>
#include <string>
#include <vector>

namespace rimeflow::voice {

constexpr uint32_t kPcmSampleRateHz = 16000;
constexpr uint8_t kPcmChannels = 1;

enum class ProviderErrorCode : int32_t {
  kNone = 0,
  kTimeout = 1,
  kNetwork = 2,
  kAuthentication = 3,
  kRateLimited = 4,
  kInvalidAudio = 5,
  kProtocol = 6,
  kCancelled = 7,
  kUnavailable = 8,
  kInternal = 9,
};

inline bool IsRetryable(ProviderErrorCode code) {
  return code == ProviderErrorCode::kTimeout ||
         code == ProviderErrorCode::kNetwork ||
         code == ProviderErrorCode::kRateLimited ||
         code == ProviderErrorCode::kUnavailable;
}

struct ProviderCapabilities {
  bool streaming_partials = true;
  bool punctuation = true;
  std::vector<std::string> languages{"zh-CN"};
  int32_t max_utterance_seconds = 120;
  bool auth_required = false;
};

enum class EventKind : int32_t {
  kPartial = 1,
  kFinal = 2,
  kError = 3,
  kClosed = 4,
};

struct ProviderEvent {
  uint64_t session_id = 0;
  EventKind kind = EventKind::kPartial;
  ProviderErrorCode error_code = ProviderErrorCode::kNone;
  std::string text;
};

enum class GateResult {
  kAccepted,
  kStaleSession,
  kInactiveSession,
};

class SessionGuard {
 public:
  explicit SessionGuard(uint64_t session_id) : session_id_(session_id) {}

  uint64_t session_id() const { return session_id_; }
  bool is_active() const { return state_ == State::kActive; }

  void Cancel() {
    if (state_ == State::kActive) {
      state_ = State::kCancelled;
    }
  }

  GateResult Accept(const ProviderEvent& event) {
    if (event.session_id != session_id_) {
      return GateResult::kStaleSession;
    }
    switch (event.kind) {
      case EventKind::kPartial:
        return state_ == State::kActive ? GateResult::kAccepted
                                        : GateResult::kInactiveSession;
      case EventKind::kFinal:
        if (state_ != State::kActive) {
          return GateResult::kInactiveSession;
        }
        state_ = State::kFinalized;
        return GateResult::kAccepted;
      case EventKind::kError:
        if (state_ != State::kActive && state_ != State::kFinalized) {
          return GateResult::kInactiveSession;
        }
        state_ = State::kClosed;
        return GateResult::kAccepted;
      case EventKind::kClosed:
        if (state_ == State::kClosed) {
          return GateResult::kInactiveSession;
        }
        state_ = State::kClosed;
        return GateResult::kAccepted;
    }
    return GateResult::kInactiveSession;
  }

 private:
  enum class State { kActive, kFinalized, kCancelled, kClosed };
  uint64_t session_id_;
  State state_ = State::kActive;
};

}  // namespace rimeflow::voice

#endif
