/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */
#pragma once

#include <app/CommandHandlerInterface.h>
#include <esp_matter.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <cstddef>
#include <cstdint>

#include "app/light_request.h"
#include "device_common/matter/matter_service.h"

class MatterLight : public chip::app::CommandHandlerInterface {
 public:
  using Event = LightRequest;

  static constexpr const char* kManualCode = "34970112332";
  static constexpr const char* kQrPayload = "MT:Y.K9042C00KA0648G00";
  static constexpr const char* kQrUrl =
      "https://project-chip.github.io/connectedhomeip/"
      "qrcode.html?data=MT:Y.K9042C00KA0648G00";

  MatterLight();

  bool begin(bool initial_light_on, bool initial_switch_on,
             bool initial_night_on = false,
             bool enable_night_endpoint = true);
  bool getEvent(Event& out, TickType_t ticks = portMAX_DELAY);

  void printOnboarding() const;
  device_common::MatterStatus getStatus() const;
  bool isCommissioned() const;

  bool setLightState(bool on);
  bool setSwitchState(bool on);
  bool setNightState(bool on);

  bool openCommissioningWindow(uint16_t timeout_seconds = 300);
  void decommission();
  void listFabrics() const;
  bool removeFabric(uint8_t fabric_index);

 private:
  static constexpr const char* kTag = "MatterLight";
  static constexpr size_t kQueueSize = 8;
  static constexpr size_t kMaxInstances = 8;

  esp_matter::node_t* node_ = nullptr;
  esp_matter::endpoint_t* ep_light_ = nullptr;
  esp_matter::endpoint_t* ep_plugin_ = nullptr;
  esp_matter::endpoint_t* ep_night_ = nullptr;
  QueueHandle_t queue_ = nullptr;
  bool started_ = false;
  bool suppress_attribute_requests_ = false;

  void InvokeCommand(HandlerContext& context) override;
  bool enqueue(const Event& event);
  LightRequest::Target targetForEndpoint(uint16_t endpoint_id) const;
  bool setOnOffAttr(esp_matter::endpoint_t* endpoint, bool on);

  static bool setEndpointLabel(esp_matter::endpoint_t* endpoint,
                               const char* label);
  static esp_err_t attrCb(esp_matter::attribute::callback_type_t type,
                          uint16_t endpoint_id, uint32_t cluster_id,
                          uint32_t attribute_id, esp_matter_attr_val_t* value,
                          void* private_data);
  static MatterLight*& instance(size_t index);
  static bool registerInstance(MatterLight* self);
  static MatterLight* findOwnerByEndpoint(uint16_t endpoint_id);
};
