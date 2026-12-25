#pragma once

#include <esp_attr.h>

#include "drivers/ir_signal.h"

// All access is serialized by IRRemote's ISR critical section. No allocations
// or logging on the edge path. Ready frames stay immutable until consumed.
class IrCapture {
 public:
  static constexpr int64_t kFrameGapUs = 40'000;
  static constexpr int64_t kQuietUs = 100'000;

  void reset(int64_t accept_after_us);
  void disable() { state_ = State::kDisabled; }
  void IRAM_ATTR onEdge(int64_t now_us, bool high);
  bool ready(int64_t now_us);
  const uint16_t* data() const { return data_; }
  size_t size() const { return size_; }

 private:
  enum class State {
    kDisabled,
    kIdle,
    kReceiving,
    kQuiet,
    kReady
  };
  State state_ = State::kDisabled;
  uint16_t data_[kIrMaxIntervals] = {};
  size_t size_ = 0;
  int64_t last_us_ = 0;
  int64_t accept_after_us_ = 0;
  bool last_high_ = true;
  bool invalid_ = false;
};
