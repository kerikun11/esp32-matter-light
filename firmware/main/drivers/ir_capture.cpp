#include "drivers/ir_capture.h"

void IrCapture::reset(int64_t accept_after_us) {
  state_ = State::kIdle;
  size_ = 0;
  invalid_ = false;
  accept_after_us_ = accept_after_us;
}

void IrCapture::onEdge(int64_t now_us, bool high) {
  if (state_ == State::kDisabled || state_ == State::kReady) return;
  if (state_ == State::kIdle) {
    if (high || now_us < accept_after_us_) return;
    state_ = State::kReceiving;
    last_us_ = now_us;
    last_high_ = false;
    return;
  }
  if (state_ == State::kReceiving) {
    const int64_t duration = now_us - last_us_;
    if (duration >= kFrameGapUs) {
      invalid_ |= !last_high_;
      state_ = State::kQuiet;
    } else if (duration <= 0 || high == last_high_ || size_ == kIrMaxIntervals) {
      invalid_ = true;
      state_ = State::kQuiet;
    } else {
      data_[size_++] = static_cast<uint16_t>(duration);
      last_high_ = high;
    }
  }
  // Ignore repeat frames until the remote has been quiet for 100 ms.
  last_us_ = now_us;
}

bool IrCapture::ready(int64_t now_us) {
  if (state_ == State::kReceiving && now_us - last_us_ >= kFrameGapUs) {
    invalid_ |= !last_high_;
    state_ = State::kQuiet;
  }
  if (state_ == State::kQuiet && now_us - last_us_ >= kQuietUs) {
    if (!invalid_ && size_ >= kIrMinIntervals && size_ < kIrMaxIntervals && size_ % 2) {
      state_ = State::kReady;
    } else {
      reset(now_us);
    }
  }
  return state_ == State::kReady;
}
