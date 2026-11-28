/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */
#pragma once

#include <cstdint>

#include "app/light_request.h"
#include "device_common/drivers/rgb_led.h"

struct SmartLightRuntimeState {
  bool light_state = false;
  bool switch_state = false;
  bool night_state = false;
  bool occupancy_state = false;
  bool is_bright = false;
  int seconds_since_last_motion = 0;
  int light_off_timeout_seconds = 0;
  bool ambient_light_mode_enabled = true;
  int64_t now_ms = 0;
  int64_t last_manual_on_ms = -1;
};

enum class LightOutput {
  kNone,
  kOn,
  kOff,
  kNight
};

class SmartLightAutomation {
 public:
  static constexpr int kOccupancyTimeoutSeconds = 3;

  static LightRequest irRequest(bool on, const SmartLightRuntimeState& state);
  static void applyRequest(const LightRequest& request,
                           SmartLightRuntimeState& state);
  static void applyOccupancyRules(SmartLightRuntimeState& state);
  static LightOutput selectOutput(const SmartLightRuntimeState& previous,
                                  const SmartLightRuntimeState& state,
                                  const LightRequest* request = nullptr);
  static RgbLed::Color selectStatusColor(const SmartLightRuntimeState& state,
                                         bool commissioned, bool connected);
};
