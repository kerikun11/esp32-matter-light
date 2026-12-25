/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#include "console/smart_light_commands.h"

#include <esp_system.h>
#include <esp_timer.h>

#include <cstdlib>

bool SmartLightCommandHandler::handle() {
  command_parser_.update();
  if (!command_parser_.available()) return false;

  const auto tokens = command_parser_.get();
  if (tokens.empty()) return false;

  const auto& cmd = tokens[0];
  if (cmd == "help" || cmd == "h") {
    printHelp();
    return false;
  }
  if (cmd == "reboot" || cmd == "b") {
    esp_restart();
    return false;
  }
  if (cmd == "info" || cmd == "i") {
    handleInfo();
    return false;
  }
  if (cmd == "hostname" || cmd == "n") {
    return handleHostname(tokens);
  }
  if (cmd == "record" || cmd == "r") {
    return handleRecord(tokens);
  }
  if (cmd == "timeout" || cmd == "t") {
    return handleTimeout(tokens);
  }
  if (cmd == "ambient" || cmd == "a") {
    return handleAmbient(tokens);
  }
  if (cmd == "nightlight" || cmd == "nl") {
    return handleNightlight(tokens);
  }
  if (cmd == "fabrics") {
    matter_light_.listFabrics();
    return false;
  }
  if (cmd == "fabric-rm") {
    return handleFabricRemove(tokens);
  }
  return false;
}

void SmartLightCommandHandler::printHelp() const {
  LOGI("Available Commands:");
  LOGI("- help              : Show this help");
  LOGI("- reboot            : Reboot the device");
  LOGI("- info              : Show device information");
  LOGI("- hostname <name>   : Set hostname (current: %s)",
       settings_.hostname.c_str());
  LOGI("- record <on|off|night> : Record IR data for Light/Night actions");
  LOGI("- timeout <seconds> : Set light OFF timeout in seconds (current: %d)",
       settings_.light_off_timeout_seconds);
  LOGI("- ambient <on|off>  : Ambient Light Mode (current: %s)",
       settings_.ambient_light_mode_enabled ? "on" : "off");
  LOGI("- nightlight <on|off> : Night Light Endpoint (current: %s, reboot required)",
       settings_.night_light_feature_enabled ? "on" : "off");
  LOGI("- fabrics           : List commissioned Matter fabrics");
  LOGI("- fabric-rm <index> : Remove a single fabric by index (see 'fabrics')");
}

void SmartLightCommandHandler::handleInfo() const {
  LOGI("Brightness Sensor Value: %f", brightness_sensor_.getNormalized());
}

bool SmartLightCommandHandler::handleHostname(
    const std::vector<std::string>& tokens) {
  if (tokens.size() < 2) {
    LOGE("Usage: hostname <name>");
    return false;
  }
  settings_.hostname = tokens[1];
  settings_store_.saveHostname(settings_.hostname);
  return true;
}

bool SmartLightCommandHandler::handleRecord(
    const std::vector<std::string>& tokens) {
  if (tokens.size() != 2 || (tokens[1] != "on" && tokens[1] != "off" && tokens[1] != "night")) {
    LOGE("Usage: record <on|off|night>");
    return false;
  }
  const IrSlot slot = tokens[1] == "on" ? IrSlot::kOn : tokens[1] == "off" ? IrSlot::kOff : IrSlot::kNight;
  if (ir_learning_.request(slot, esp_timer_get_time() / 1000, false)) {
    LOGI("[IR] Learning requested (10 seconds)");
  } else {
    LOGW("[IR] Learning already in progress");
  }
  return false;
}

bool SmartLightCommandHandler::handleTimeout(
    const std::vector<std::string>& tokens) {
  if (tokens.size() < 2) {
    LOGE("Usage: timeout <seconds>");
    return false;
  }

  const int seconds = atoi(tokens[1].c_str());
  if (seconds <= 0) {
    LOGE("timeout must be greater than 0");
    return false;
  }

  settings_.light_off_timeout_seconds = seconds;
  settings_store_.saveLightOffTimeoutSeconds(seconds);
  return false;
}

bool SmartLightCommandHandler::handleAmbient(
    const std::vector<std::string>& tokens) {
  if (tokens.size() < 2) {
    LOGE("Usage: ambient <on|off>");
    return false;
  }

  if (tokens[1] == "on") {
    settings_.ambient_light_mode_enabled = true;
  } else if (tokens[1] == "off") {
    settings_.ambient_light_mode_enabled = false;
  } else {
    LOGE("Usage: ambient <on|off>");
    return false;
  }

  settings_store_.saveAmbientLightModeEnabled(
      settings_.ambient_light_mode_enabled);
  return false;
}

bool SmartLightCommandHandler::handleNightlight(
    const std::vector<std::string>& tokens) {
  if (tokens.size() < 2) {
    LOGE("Usage: nightlight <on|off>");
    return false;
  }

  if (tokens[1] == "on") {
    settings_.night_light_feature_enabled = true;
  } else if (tokens[1] == "off") {
    settings_.night_light_feature_enabled = false;
  } else {
    LOGE("Usage: nightlight <on|off>");
    return false;
  }

  settings_store_.saveNightLightFeatureEnabled(
      settings_.night_light_feature_enabled);
  LOGI("[NightLight] %s -> rebooting...",
       settings_.night_light_feature_enabled ? "on" : "off");
  esp_restart();
  return false;
}

bool SmartLightCommandHandler::handleFabricRemove(
    const std::vector<std::string>& tokens) {
  if (tokens.size() < 2) {
    LOGE("Usage: fabric-rm <index>");
    return false;
  }

  const int index = atoi(tokens[1].c_str());
  if (index <= 0 || index > 255) {
    LOGE("fabric-rm: index must be 1-255 (see 'fabrics')");
    return false;
  }

  matter_light_.removeFabric(static_cast<uint8_t>(index));
  return false;
}
