#include "app/ir_learning.h"

#include <utility>

bool IrLearning::request(IrSlot slot, int64_t now_ms, bool from_web) {
  if (status_ != Status::kIdle || (slot != IrSlot::kOn && slot != IrSlot::kOff && slot != IrSlot::kNight)) return false;
  slot_ = slot;
  from_web_ = from_web;
  deadline_ms_ = now_ms + kTimeoutMs;
  status_ = Status::kQueued;
  return true;
}

void IrLearning::acknowledge() {
  if (!pending() && status_ != Status::kCancelled) status_ = Status::kIdle;
}

void IrLearning::cancel() {
  if (pending())
    status_ = Status::kCancelled;
  else
    acknowledge();
}

bool IrLearning::poll(int64_t now_ms, IrData& normal_frame) {
  if (status_ == Status::kCancelled) {
    remote_.clear();
    status_ = Status::kIdle;
    return false;
  }
  if (!pending()) return remote_.receive(normal_frame);
  if (status_ == Status::kQueued) {
    remote_.clear();
    status_ = Status::kListening;
  }
  if (now_ms >= deadline_ms_) {
    remote_.clear();
    status_ = Status::kTimedOut;
    return false;
  }
  IrData learned;
  if (!remote_.receive(learned)) return false;
  // Replace the active signal and report success only after saving succeeds.
  if (!store_.saveIrData(slot_, learned)) {
    status_ = Status::kSaveFailed;
    return false;
  }
  switch (slot_) {
    case IrSlot::kOn:
      settings_.ir_data_light_on = std::move(learned);
      break;
    case IrSlot::kOff:
      settings_.ir_data_light_off = std::move(learned);
      break;
    case IrSlot::kNight:
      settings_.ir_data_night = std::move(learned);
      break;
  }
  status_ = Status::kSucceeded;
  return false;
}
