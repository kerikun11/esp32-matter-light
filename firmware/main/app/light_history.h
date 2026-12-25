#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#include "app/light_request.h"
#include "device_common/system/lockable.h"

// Numeric records only: no allocations on the control path.
enum class HistoryKind : uint8_t {
  kBoot,
  kAccepted,
  kRejected,
  kBefore,
  kAfter,
  kOccupancy,
  kIrSent,
  kIrMissing,
  kObserved,
  kObservationCancelled,
  kSettings,
  kMatterReport,
  kIrReceived,
  kIrFailed
};
struct HistorySnapshot {
  int32_t idle_seconds = -1;
  int32_t timeout_seconds = 0;
  uint8_t flags = 0;  // light, switch, night, occupied, bright, ambient enabled
  uint8_t brightness = 0;
  uint8_t threshold = 0;
};
struct HistoryEvent {
  int64_t time_ms = 0;
  uint32_t sequence = 0;
  uint32_t operation_id = 0;
  uint32_t detail = 0;  // IR length, observation elapsed ms, report failures
  HistoryKind kind = HistoryKind::kBoot;
  RequestSource source = RequestSource::kSystem;
  uint8_t target = 0;
  uint8_t action = 0;
  HistorySnapshot snapshot;
};
struct HistoryPage {
  uint32_t boot_id, oldest, latest, overwritten;
  size_t count;
};
class LightHistory {
 public:
  static constexpr uint32_t kCapacity = 512;
  static LightHistory& instance();
  void begin(uint32_t boot_id);
  uint32_t nextOperation();
  void append(HistoryEvent event);
  HistoryPage read(uint32_t after, uint32_t through, HistoryEvent* out, size_t capacity);

 private:
  Mutex mutex_;
  std::array<HistoryEvent, kCapacity> events_{};
  uint32_t boot_id_ = 0, sequence_ = 0, operation_id_ = 0;
};
// One pending observation, driven by the application's monotonic clock.
struct PendingObservation {
  LightRequest request{};
  int64_t sent_ms = 0;
  bool active = false;
  bool due(int64_t now_ms) const { return active && now_ms - sent_ms >= 5000; }
};
