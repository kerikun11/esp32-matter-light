/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#include "app/smart_light_automation.h"

#include <algorithm>

#include "device_common/system/app_log.h"

LightRequest SmartLightAutomation::irRequest(bool on, const SmartLightRuntimeState& state) {
  // A remote OFF also extinguishes night mode; it is only a sensor toggle
  // when the physical lighting mode is already off.
  const bool changes_output = on ? !state.light_state : (state.light_state || state.night_state);
  return changes_output
             ? LightRequest{LightRequest::Target::kLight, on ? LightRequest::Action::kOn : LightRequest::Action::kOff}
             : LightRequest{LightRequest::Target::kSwitch, LightRequest::Action::kToggle};
}

void SmartLightAutomation::applyRequest(const LightRequest& request,
                                        SmartLightRuntimeState& state) {
  const auto value = [&request](bool current) {
    return request.action == LightRequest::Action::kToggle
               ? !current
               : request.action == LightRequest::Action::kOn;
  };
  switch (request.target) {
    case LightRequest::Target::kLight:
      state.light_state = value(state.light_state);
      state.night_state = false;
      // Apply the documented occupancy interlock even for a repeated command.
      state.switch_state = state.occupancy_state ? state.light_state
                                                 : !state.light_state;
      state.last_manual_on_ms = state.light_state ? state.now_ms : -1;
      break;
    case LightRequest::Target::kNight:
      state.night_state = value(state.night_state);
      if (state.night_state) {
        state.light_state = false;
        state.switch_state = false;
        state.last_manual_on_ms = -1;
      }
      break;
    case LightRequest::Target::kSwitch:
      state.switch_state = value(state.switch_state) && !state.night_state;
      applyOccupancyRules(state);
      break;
  }
}

void SmartLightAutomation::applyOccupancyRules(SmartLightRuntimeState& state) {
  if (!state.switch_state || state.night_state) return;

  if (!state.light_state && state.occupancy_state &&
      (!state.ambient_light_mode_enabled || !state.is_bright)) {
    state.light_state = true;
    LOGW("[LightState] 1 (Occupancy Sensor)");
  }

  // Occupancy debounce and the off timeout must not contradict one another.
  // A manual ON also starts a fresh timeout, independent of old PIR history.
  int64_t idle_ms = static_cast<int64_t>(state.seconds_since_last_motion) * 1000;
  if (state.last_manual_on_ms >= 0) {
    idle_ms = std::min(idle_ms, state.now_ms - state.last_manual_on_ms);
  }
  if (state.light_state && !state.occupancy_state &&
      idle_ms >= static_cast<int64_t>(state.light_off_timeout_seconds) * 1000) {
    state.light_state = false;
    state.last_manual_on_ms = -1;
    LOGW("[LightState] 0 (Occupancy Sensor)");
  }
}

LightOutput SmartLightAutomation::selectOutput(
    const SmartLightRuntimeState& previous, const SmartLightRuntimeState& state,
    const LightRequest* request) {
  // Light and night share one physical lamp. Choose exactly one final command;
  // never emit an OFF after switching to the other lighting mode.
  const bool repeat_light = request && request->target == LightRequest::Target::kLight;
  const bool repeat_night = request && request->target == LightRequest::Target::kNight;
  if (state.light_state) {
    return (!previous.light_state || repeat_light) ? LightOutput::kOn : LightOutput::kNone;
  }
  if (state.night_state) {
    return (!previous.night_state || repeat_night) ? LightOutput::kNight : LightOutput::kNone;
  }
  return (previous.light_state || previous.night_state || repeat_light || repeat_night)
             ? LightOutput::kOff
             : LightOutput::kNone;
}

RgbLed::Color SmartLightAutomation::selectStatusColor(
    const SmartLightRuntimeState& state, bool commissioned, bool connected) {
  if (!commissioned) return RgbLed::Color::kMagenta;
  if (!connected) return RgbLed::Color::kRed;
  if (!state.switch_state) return RgbLed::Color::kOff;

  if (!state.light_state && state.ambient_light_mode_enabled && state.is_bright) {
    return state.occupancy_state ? RgbLed::Color::kCyan : RgbLed::Color::kYellow;
  }

  return state.occupancy_state ? RgbLed::Color::kBlue : RgbLed::Color::kWhite;
}
