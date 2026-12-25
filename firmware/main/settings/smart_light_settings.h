/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */
#pragma once

#include <string>

#include "device_common/storage/nvs_store.h"
#include "device_common/system/app_log.h"
#include "drivers/ir_signal.h"

enum class IrSlot { kOn, kOff, kNight };

struct SmartLightSettings {
  static constexpr const char* kPrefNamespace = "matter";
  static constexpr const char* kPrefDeviceName = "device_name";
  static constexpr const char* kPrefHostname = "hostname";
  static constexpr const char* kPrefTimeout = "timeout";
  static constexpr const char* kPrefAmbient = "ambient";
  static constexpr const char* kPrefAmbientThreshold = "ambient_th";
  static constexpr const char* kPrefIrOn = "ir_on";
  static constexpr const char* kPrefIrOff = "ir_off";
  static constexpr const char* kPrefIrNight = "ir_night";
  static constexpr const char* kPrefNightFeature = "night_feat";

  static constexpr const char* kDeviceNameDefault = "KERI's Light Hub";
  static constexpr const char* kHostnameDefault = "esp32-matter-light";
  static constexpr int kLightOffTimeoutSecondsDefault = 5 * 60;
  static constexpr int kAmbientLightThresholdPercentDefault = 50;

  std::string device_name = kDeviceNameDefault;
  std::string hostname = kHostnameDefault;
  int light_off_timeout_seconds = kLightOffTimeoutSecondsDefault;
  bool ambient_light_mode_enabled = true;
  int ambient_light_threshold_percent = kAmbientLightThresholdPercentDefault;
  bool night_light_feature_enabled = true;
  IrData ir_data_light_on;
  IrData ir_data_light_off;
  IrData ir_data_night;
};

class SmartLightSettingsStore {
 public:
  bool begin();
  SmartLightSettings load();

  void saveDeviceName(const std::string& device_name);
  void saveHostname(const std::string& hostname);
  void saveLightOffTimeoutSeconds(int seconds);
  void saveAmbientLightModeEnabled(bool enabled);
  void saveAmbientLightThresholdPercent(int threshold_percent);
  void saveNightLightFeatureEnabled(bool enabled);
  bool saveIrData(IrSlot slot, const IrData& data);

 private:
  NvsStore storage_;
};
