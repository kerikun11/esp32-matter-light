#include "app/light_history.h"

#include <algorithm>

LightHistory& LightHistory::instance() {
  static LightHistory history;
  return history;
}
void LightHistory::begin(uint32_t boot_id) {
  Lock lock(mutex_);
  boot_id_ = boot_id;
}
uint32_t LightHistory::nextOperation() {
  Lock lock(mutex_);
  return ++operation_id_;
}
void LightHistory::append(HistoryEvent event) {
  Lock lock(mutex_);
  event.sequence = ++sequence_;
  events_[(sequence_ - 1) % kCapacity] = event;
}
HistoryPage LightHistory::read(uint32_t after, uint32_t through, HistoryEvent* out, size_t capacity) {
  Lock lock(mutex_);
  const uint32_t oldest = sequence_ > kCapacity ? sequence_ - kCapacity + 1 : 1;
  HistoryPage page{boot_id_, oldest, sequence_, sequence_ > kCapacity ? sequence_ - kCapacity : 0, 0};
  const uint32_t end = through ? std::min(through, sequence_) : sequence_;
  if (after >= end) return page;
  for (uint32_t seq = std::max(after + 1, oldest); seq <= end && page.count < capacity; ++seq)
    out[page.count++] = events_[(seq - 1) % kCapacity];
  return page;
}
static_assert(sizeof(HistoryEvent) <= 40, "Keep history RAM bounded");
