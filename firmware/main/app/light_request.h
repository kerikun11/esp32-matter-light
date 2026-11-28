/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#pragma once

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
};
