/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#include "app/smart_light_controller.h"

#include <esp_netif.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mdns.h>

#include <algorithm>
#include <climits>

#include "device_common/ota/ota_service.h"
#include "device_common/system/app_log.h"

SmartLightController::SmartLightController()
    : ir_learning_(ir_remote_, settings_, settings_store_),
      command_handler_(command_parser_, settings_, settings_store_, ir_learning_,
                       brightness_sensor_, matter_light_),
      web_(settings_, settings_mutex_, settings_store_, ir_learning_) {}

bool SmartLightController::begin() {
  LightHistory::instance().begin(esp_random());
  record(HistoryKind::kBoot, state_, esp_reset_reason());
  led_.setBackground(RgbLed::Color::kGreen);

  if (!settings_store_.begin()) {
    LOGE("[NVS] Failed to open settings");
    return false;
  }
  settings_ = settings_store_.load();

  ir_remote_.begin(CONFIG_APP_PIN_IR_TRANSMITTER, CONFIG_APP_PIN_IR_RECEIVER);

  state_.light_state = false;
  state_.switch_state = true;
  state_.night_state = false;
  // Must run before Matter starts Wi-Fi.
  if (NetworkHealth::prepareWifi() != ESP_OK) LOGW("[Net] Wi-Fi preparation failed");
  if (!matter_light_.begin(state_.light_state, state_.switch_state, state_.night_state,
                           settings_.night_light_feature_enabled)) return false;

  network_.begin(settings_.hostname);
  web_.begin();
  if (!web_.rawHandle()) return false;
  registerOtaHandlers(web_.rawHandle());
  return true;
}

void SmartLightController::handle() {
  network_.handle();

  btn_.update();
  led_.update();
  motion_sensor_.update();

  // Locked for the rest of this function: settings_ (read/written below,
  // directly and via syncHostnames_()/command_handler_ and applyIrInput()/
  // commitOutputs_()) is shared with web_'s HTTP worker task.
  Lock lock(settings_mutex_);
  brightness_sensor_.update(
      static_cast<float>(settings_.ambient_light_threshold_percent) / 100.0f);
  if (web_.consumeRebootRequested()) {
    esp_restart();
  }
  syncHostnames();

  SmartLightRuntimeState state = buildRuntimeState();
  active_request_ = {};
  observe();
  const auto current_settings = snapshot(state);
  if (current_settings.timeout_seconds != last_settings_.timeout_seconds ||
      current_settings.threshold != last_settings_.threshold ||
      (current_settings.flags & 32) != (last_settings_.flags & 32)) {
    record(HistoryKind::kSettings, state);
    last_settings_ = current_settings;
  }
  if (state.occupancy_state != last_occupancy_state_) record(HistoryKind::kOccupancy, state);
  WebAction web_action = WebAction::kNone;
  bool web_requested_value = false;
  LightRequest request{};
  if (web_.consumeRequestedLightState(web_requested_value)) {
    web_action = WebAction::kLight;
    request.target = LightRequest::Target::kLight;
  } else if (web_.consumeRequestedSwitchState(web_requested_value)) {
    web_action = WebAction::kSwitch;
    request.target = LightRequest::Target::kSwitch;
  } else if (web_.consumeRequestedNightState(web_requested_value)) {
    web_action = WebAction::kNight;
    request.target = LightRequest::Target::kNight;
  }
  if (web_action != WebAction::kNone) {
    auto directly_requested_state = state;
    if (web_action == WebAction::kLight) directly_requested_state.light_state = web_requested_value;
    if (web_action == WebAction::kSwitch) directly_requested_state.switch_state = web_requested_value;
    if (web_action == WebAction::kNight) directly_requested_state.night_state = web_requested_value;
    request.action = web_requested_value ? LightRequest::Action::kOn : LightRequest::Action::kOff;
    request.source = RequestSource::kWeb;
    request.operation_id = web_.requestedOperationId();
    applyRequest(request, state);
    reportWebAction(web_action, web_requested_value, directly_requested_state, state);
    // Publish/complete this transaction before accepting another source.
    web_.setObservedStates(state.light_state, state.switch_state, state.night_state,
                           static_cast<int>(brightness_sensor_.getNormalized() * 100.0f + 0.5f));
    web_.completeAction();
  }
  applyMatterEvents(state);
  if (btn_.pressed()) applyRequest({LightRequest::Target::kLight, LightRequest::Action::kToggle, 0, RequestSource::kButton}, state);
  applyIrInput(state);
  const auto before_automation = state;
  SmartLightAutomation::applyOccupancyRules(state);
  if (before_automation.light_state != state.light_state) {
    active_request_ = {LightRequest::Target::kLight,
                       state.light_state ? LightRequest::Action::kOn : LightRequest::Action::kOff,
                       LightHistory::instance().nextOperation(), RequestSource::kOccupancy};
    record(HistoryKind::kBefore, before_automation);
    record(HistoryKind::kAfter, state);
  }
  commitOutputs(state);
  reportMatterStates();
  // Publish only after physical output and logical state have been committed.
  web_.setObservedStates(
      state.light_state, state.switch_state, state.night_state,
      static_cast<int>(brightness_sensor_.getNormalized() * 100.0f + 0.5f));
  updateOccupancyLog(state.occupancy_state);
  updateStatusLed(state);
  handleDecommission();
}

void SmartLightController::syncHostnames() {
  bool hostname_updated = command_handler_.handle();
  if (web_.hostnameUpdated()) {
    hostname_updated = true;
    web_.clearHostnameUpdated();
  }

  if (hostname_updated) network_.setHostname(settings_.hostname);
}

SmartLightRuntimeState SmartLightController::buildRuntimeState() const {
  SmartLightRuntimeState state = state_;
  state.now_ms = esp_timer_get_time() / 1000;
  state.seconds_since_last_motion = motion_sensor_.getSecondsSinceLastMotion();
  state.occupancy_state =
      motion_sensor_.isOccupied(SmartLightAutomation::kOccupancyTimeoutSeconds);
  state.is_bright = brightness_sensor_.isBright();
  state.light_off_timeout_seconds = settings_.light_off_timeout_seconds;
  state.ambient_light_mode_enabled = settings_.ambient_light_mode_enabled;
  return state;
}

void SmartLightController::commitOutputs(const SmartLightRuntimeState& state,
                                         const LightRequest* request) {
  const auto output = SmartLightAutomation::selectOutput(state_, state, request);
  switch (output) {
    case LightOutput::kOn:
      sendIrSignal(settings_.ir_data_light_on, "Light ON", state);
      break;
    case LightOutput::kOff:
      sendIrSignal(settings_.ir_data_light_off, "Light OFF", state);
      break;
    case LightOutput::kNight:
      sendIrSignal(settings_.ir_data_night, "Night ON", state);
      break;
    case LightOutput::kNone:
      break;
  }
  if (request || state_.light_state != state.light_state ||
      state_.switch_state != state.switch_state || state_.night_state != state.night_state) {
    matter_report_pending_ = true;
    report_request_ = active_request_;
    next_matter_report_ms_ = 0;
  }
  state_ = state;
}

void SmartLightController::applyRequest(const LightRequest& request,
                                        SmartLightRuntimeState& state) {
  active_request_ = request;
  last_ir_error_ = ESP_OK;
  if (!active_request_.operation_id) {
    active_request_.operation_id = LightHistory::instance().nextOperation();
    record(HistoryKind::kAccepted, state);
  }
  brightness_sensor_.update(static_cast<float>(settings_.ambient_light_threshold_percent) / 100.0f);
  record(HistoryKind::kBefore, state);
  // Refresh after a preceding IR transmission, which can block for >100 ms.
  state.now_ms = esp_timer_get_time() / 1000;
  if (state.seconds_since_last_motion == INT_MAX) {
    LOGI("[Request] target=%u action=%u bright=%d occupied=%d idle=never",
         static_cast<unsigned>(request.target),
         static_cast<unsigned>(request.action), state.is_bright,
         state.occupancy_state);
  } else {
    LOGI("[Request] target=%u action=%u bright=%d occupied=%d idle=%ds",
         static_cast<unsigned>(request.target),
         static_cast<unsigned>(request.action), state.is_bright,
         state.occupancy_state, state.seconds_since_last_motion);
  }
  SmartLightAutomation::applyRequest(request, state);
  record(HistoryKind::kAfter, state);
  commitOutputs(state, &request);
}

void SmartLightController::reportMatterStates() {
  const int64_t now_ms = esp_timer_get_time() / 1000;
  if (!matter_report_pending_ || now_ms < next_matter_report_ms_) return;
  // Report the FINAL state even if it equals the state before the request.
  // Reports are retried independently of IR; a report failure must not cause
  // repeated physical output or mark the failed report as delivered.
  const bool light_ok = matter_light_.setLightState(state_.light_state);
  const bool switch_ok = matter_light_.setSwitchState(state_.switch_state);
  const bool night_ok = matter_light_.setNightState(state_.night_state);
  matter_report_pending_ = !(light_ok && switch_ok && night_ok);
  record(HistoryKind::kMatterReport, state_, (!light_ok) | ((!switch_ok) << 1) | ((!night_ok) << 2), &report_request_);
  next_matter_report_ms_ = now_ms + 1000;
}

void SmartLightController::sendIrSignal(const IrData& data,
                                        const char* label, const SmartLightRuntimeState& state) {
  LOGI("[IR-Tx] %s (size: %zu)", label, data.size());
  led_.blinkOnce(RgbLed::Color::kGreen);
  if (data.empty()) {
    last_ir_error_ = ESP_ERR_NOT_FOUND;
    led_.blinkOnce(RgbLed::Color::kRed);
    record(HistoryKind::kIrMissing, state);
    return;
  }
  if (observation_.active) {
    record(HistoryKind::kObservationCancelled, buildRuntimeState(), 0, &observation_.request);
    observation_.active = false;
  }
  last_ir_error_ = ir_remote_.send(data);
  if (last_ir_error_ != ESP_OK) {
    LOGE("[IR-Tx] %s failed: %s", label, esp_err_to_name(last_ir_error_));
    record(HistoryKind::kIrFailed, state, static_cast<uint32_t>(last_ir_error_));
    led_.blinkOnce(RgbLed::Color::kRed);
    return;
  }
  observation_ = {active_request_, esp_timer_get_time() / 1000, true};
  record(HistoryKind::kIrSent, state, data.size());
  LOGI("[IR-Tx] %s sent", label);
  vTaskDelay(pdMS_TO_TICKS(100));
}

void SmartLightController::applyMatterEvents(SmartLightRuntimeState& state) {
  MatterLight::Event event;
  if (!matter_light_.getEvent(event, 0)) return;

  applyRequest(event, state);
}

void SmartLightController::applyIrInput(SmartLightRuntimeState& state) {
  using Status = IrLearning::Status;
  const auto previous = ir_learning_.status();
  const bool was_pending = ir_learning_.pending();
  IrData ir_data;
  const bool normal_frame = ir_learning_.poll(esp_timer_get_time() / 1000, ir_data);
  const auto current = ir_learning_.status();
  if (previous == Status::kQueued && current == Status::kListening) {
    led_.blinkOnce(RgbLed::Color::kGreen, IrLearning::kTimeoutMs);
  }
  if (was_pending && !ir_learning_.pending()) {
    const bool success = current == Status::kSucceeded;
    led_.blinkOnce(success ? RgbLed::Color::kGreen : RgbLed::Color::kRed, 500);
    LOGI("[IR] Learning %s", success ? "saved" : current == Status::kSaveFailed ? "save failed" : "timed out");
    if (!ir_learning_.fromWeb()) ir_learning_.acknowledge();
  }
  if (!normal_frame) return;
  LightRequest received{LightRequest::Target::kLight, LightRequest::Action::kToggle,
                        LightHistory::instance().nextOperation(), RequestSource::kIr};
  const bool received_on = isIrDataEqual(ir_data, settings_.ir_data_light_on);
  const bool received_off = isIrDataEqual(ir_data, settings_.ir_data_light_off);
  received.action = received_on ? LightRequest::Action::kOn : LightRequest::Action::kOff;
  // Preserve the original remote signal before resolving a sensor-toggle request.
  record(HistoryKind::kIrReceived, state, received_on != received_off ? ir_data.size() : 0, &received);
  if (received_on && !received_off) {
    LOGI("[IR-Rx] Light ON Signal Received");
    auto request = SmartLightAutomation::irRequest(true, state);
    request.source = RequestSource::kIr;
    request.operation_id = received.operation_id;
    applyRequest(request, state);
    if (last_ir_error_ == ESP_OK) led_.blinkOnce(RgbLed::Color::kGreen);
    return;
  }

  if (received_off && !received_on) {
    LOGI("[IR-Rx] Light OFF Signal Received");
    auto request = SmartLightAutomation::irRequest(false, state);
    request.source = RequestSource::kIr;
    request.operation_id = received.operation_id;
    applyRequest(request, state);
    if (last_ir_error_ == ESP_OK) led_.blinkOnce(RgbLed::Color::kGreen);
    return;
  }

  LOGW("[IR-Rx] Unknown or ambiguous signal received");
  IRRemote::print(ir_data);
}

void SmartLightController::updateOccupancyLog(bool occupancy_state) {
  if (last_occupancy_state_ == occupancy_state) return;
  last_occupancy_state_ = occupancy_state;
  if (occupancy_state) {
    LOGI("[PIR] Motion Detected");
  } else {
    LOGI("[PIR] No Motion Timeout");
  }
}

void SmartLightController::updateStatusLed(
    const SmartLightRuntimeState& state) {
  led_.setBackground(SmartLightAutomation::selectStatusColor(
      state, matter_light_.isCommissioned() && !matter_light_.getStatus().commissioning_open, network_.hasIpv4()));
}

void SmartLightController::reportWebAction(
    WebAction action, bool requested_value,
    const SmartLightRuntimeState& directly_requested_state,
    const SmartLightRuntimeState& final_state) {
  if (action == WebAction::kNone) return;
  if (last_ir_error_ != ESP_OK) {
    web_.showStatus(last_ir_error_ == ESP_ERR_NOT_FOUND
                        ? "赤外線信号が未登録のため、送信できませんでした。"
                        : "赤外線信号を送信できませんでした。履歴を確認してください。", true);
    return;
  }

  const char* action_label = "";
  switch (action) {
    case WebAction::kLight:
      action_label = "照明";
      break;
    case WebAction::kSwitch:
      action_label = "人感センサ連動";
      break;
    case WebAction::kNight:
      action_label = "常夜灯";
      break;
    case WebAction::kNone:
      return;
  }

  const bool final_value = action == WebAction::kLight    ? final_state.light_state
                           : action == WebAction::kSwitch ? final_state.switch_state
                                                          : final_state.night_state;
  std::string message = action_label;
  if (final_value != requested_value) {
    message += "の操作は、連動条件により適用されませんでした。";
  } else {
    message += final_value ? "をオンにしました。" : "をオフにしました。";
  }

  std::string linked_changes;
  auto append_change = [&linked_changes](const char* label, bool value) {
    if (!linked_changes.empty()) linked_changes += "、";
    linked_changes += label;
    linked_changes += value ? "をオン" : "をオフ";
  };

  if (action != WebAction::kLight &&
      directly_requested_state.light_state != final_state.light_state) {
    append_change("照明", final_state.light_state);
  }
  if (action != WebAction::kSwitch &&
      directly_requested_state.switch_state != final_state.switch_state) {
    append_change("人感センサ連動", final_state.switch_state);
  }
  if (action != WebAction::kNight &&
      directly_requested_state.night_state != final_state.night_state) {
    append_change("常夜灯", final_state.night_state);
  }

  if (!linked_changes.empty()) {
    message += " 連動して";
    message += linked_changes;
    message += "にしました。";
  }
  web_.showStatus(message);
}

void SmartLightController::handleDecommission() {
  if (btn_.longHoldStarted()) led_.blinkOnce(RgbLed::Color::kMagenta);
  if (btn_.longPressed()) {
    if (matter_light_.isCommissioned()) {
      matter_light_.decommission();
    } else {
      matter_light_.openCommissioningWindow();
    }
  }

  if (!matter_light_.isCommissioned()) {
    static int64_t last_pairing_log_ms = 0;
    const int64_t now = esp_timer_get_time() / 1000;
    if (now - last_pairing_log_ms > 10000) {
      last_pairing_log_ms = now;
      matter_light_.printOnboarding();
    }
  }
}

HistorySnapshot SmartLightController::snapshot(const SmartLightRuntimeState& state) const {
  return {state.seconds_since_last_motion == INT_MAX ? -1 : state.seconds_since_last_motion,
          state.light_off_timeout_seconds,
          static_cast<uint8_t>(state.light_state | (state.switch_state << 1) |
                               (state.night_state << 2) | (state.occupancy_state << 3) |
                               (state.is_bright << 4) | (state.ambient_light_mode_enabled << 5)),
          static_cast<uint8_t>(brightness_sensor_.getNormalized() * 100.0f + 0.5f),
          static_cast<uint8_t>(settings_.ambient_light_threshold_percent)};
}
void SmartLightController::record(HistoryKind kind, const SmartLightRuntimeState& state,
                                  uint32_t detail, const LightRequest* request) {
  const auto& cause = request ? *request : active_request_;
  LightHistory::instance().append({esp_timer_get_time() / 1000, 0,
                                   cause.operation_id, detail, kind, cause.source,
                                   static_cast<uint8_t>(cause.target), static_cast<uint8_t>(cause.action), snapshot(state)});
}
void SmartLightController::observe() {
  const int64_t now = esp_timer_get_time() / 1000;
  if (!observation_.due(now)) return;
  brightness_sensor_.update(static_cast<float>(settings_.ambient_light_threshold_percent) / 100.0f);
  record(HistoryKind::kObserved, buildRuntimeState(),
         esp_timer_get_time() / 1000 - observation_.sent_ms, &observation_.request);
  observation_.active = false;
}
