/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#pragma once
#include <cstdint>

enum class RequestSource : uint8_t {
  kSystem,
  kMatter,
  kWeb,
  kButton,
  kIr,
  kOccupancy
};

// An intent, never a snapshot of unrelated endpoint attributes. Toggle is
// resolved by the app task against the result of the preceding request.
struct LightRequest {
  enum class Target {
    kLight,
    kSwitch,
    kNight
  };
  enum class Action {
    kOff,
    kOn,
    kToggle
  };
  Target target;
  Action action;
  uint32_t operation_id = 0;
  RequestSource source = RequestSource::kSystem;
};
