#pragma once

#include "drivers/ir_remote.h"
#include "settings/smart_light_settings.h"

// Shared mailbox protected by the controller's settings mutex. Only poll()
// touches the hardware/settings and is called by the app task. A completed
// result stays reserved for its requester until acknowledge() is called.
class IrLearning {
 public:
  enum class Status {
    kIdle,
    kQueued,
    kListening,
    kSucceeded,
    kTimedOut,
    kSaveFailed,
    kCancelled
  };
  static constexpr int64_t kTimeoutMs = 10'000;

  IrLearning(IRRemote& remote, SmartLightSettings& settings, SmartLightSettingsStore& store)
      : remote_(remote), settings_(settings), store_(store) {}

  bool request(IrSlot slot, int64_t now_ms, bool from_web);
  Status status() const { return status_; }
  bool fromWeb() const { return from_web_; }
  bool pending() const { return status_ == Status::kQueued || status_ == Status::kListening; }
  void acknowledge();
  void cancel();
  // Returns only ordinary remote frames; learned frames never become commands.
  bool poll(int64_t now_ms, IrData& normal_frame);

 private:
  IRRemote& remote_;
  SmartLightSettings& settings_;
  SmartLightSettingsStore& store_;
  Status status_ = Status::kIdle;
  IrSlot slot_ = IrSlot::kOn;
  int64_t deadline_ms_ = 0;
  bool from_web_ = false;
};
