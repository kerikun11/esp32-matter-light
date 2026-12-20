/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */

#include "matter/matter_light.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <app-common/zap-generated/ids/Clusters.h>
#include <app/CommandHandlerInterfaceRegistry.h>
#include <app/server/Server.h>
#include <esp_log.h>
#include <esp_matter_attribute.h>
#include <esp_matter_cluster.h>
#include <esp_matter_endpoint.h>
#include <esp_matter_feature.h>
#include <esp_timer.h>
#include <inttypes.h>
#include <platform/PlatformManager.h>

#include <algorithm>
#include <cstring>

#include "app/light_history.h"

MatterLight::MatterLight()
    : CommandHandlerInterface(chip::NullOptional,
                              chip::app::Clusters::OnOff::Id) {}

bool MatterLight::begin(bool initial_light_on, bool initial_switch_on,
                        bool initial_night_on, bool enable_night_endpoint) {
  esp_matter::node::config_t node_config{};
  node_ = esp_matter::node::create(&node_config, &MatterLight::attrCb, nullptr,
                                   this);
  if (!node_) {
    ESP_LOGE(kTag, "node::create failed");
    return false;
  }

  esp_matter::endpoint::on_off_light::config_t light_config{};
  light_config.on_off.on_off = initial_light_on;
  ep_light_ = esp_matter::endpoint::on_off_light::create(
      node_, &light_config, 0, this);
  if (!ep_light_ || !setEndpointLabel(ep_light_, "照明") ||
      !setOnOffAttr(ep_light_, initial_light_on)) {
    ESP_LOGE(kTag, "light::create failed");
    return false;
  }

  esp_matter::endpoint::on_off_plug_in_unit::config_t switch_config{};
  switch_config.on_off.on_off = initial_switch_on;
  ep_plugin_ = esp_matter::endpoint::on_off_plug_in_unit::create(
      node_, &switch_config, 0, this);
  if (!ep_plugin_ || !setEndpointLabel(ep_plugin_, "人感") ||
      !setOnOffAttr(ep_plugin_, initial_switch_on)) {
    ESP_LOGE(kTag, "plugin::create failed");
    return false;
  }

  if (enable_night_endpoint) {
    esp_matter::endpoint::on_off_plug_in_unit::config_t night_config{};
    night_config.on_off.on_off = initial_night_on;
    ep_night_ = esp_matter::endpoint::on_off_plug_in_unit::create(
        node_, &night_config, 0, this);
    if (!ep_night_ || !setEndpointLabel(ep_night_, "常夜灯") ||
        !setOnOffAttr(ep_night_, initial_night_on)) {
      ESP_LOGE(kTag, "night::create failed");
      return false;
    }
  }

  if (!registerInstance(this)) {
    ESP_LOGE(kTag, "instance registry full");
    return false;
  }

  queue_ = xQueueCreate(kQueueSize, sizeof(Event));
  if (!queue_) {
    ESP_LOGE(kTag, "xQueueCreate failed");
    return false;
  }

  if (chip::app::CommandHandlerInterfaceRegistry::Instance()
          .RegisterCommandHandler(this) != CHIP_NO_ERROR) {
    ESP_LOGE(kTag, "command handler registration failed");
    return false;
  }

  if (esp_matter::start(nullptr) != ESP_OK) {
    ESP_LOGE(kTag, "esp_matter::start failed");
    return false;
  }

  started_ = true;
  if (ep_night_) {
    ESP_LOGI(kTag,
             "light_ep=0x%04x(%s) plugin_ep=0x%04x(%s) "
             "night_ep=0x%04x(%s)",
             esp_matter::endpoint::get_id(ep_light_),
             initial_light_on ? "ON" : "OFF",
             esp_matter::endpoint::get_id(ep_plugin_),
             initial_switch_on ? "ON" : "OFF",
             esp_matter::endpoint::get_id(ep_night_),
             initial_night_on ? "ON" : "OFF");
  } else {
    ESP_LOGI(kTag,
             "light_ep=0x%04x(%s) plugin_ep=0x%04x(%s) "
             "night_ep=disabled",
             esp_matter::endpoint::get_id(ep_light_),
             initial_light_on ? "ON" : "OFF",
             esp_matter::endpoint::get_id(ep_plugin_),
             initial_switch_on ? "ON" : "OFF");
  }
  printOnboarding();
  return true;
}

bool MatterLight::getEvent(Event& out, TickType_t ticks) {
  return queue_ && xQueueReceive(queue_, &out, ticks) == pdTRUE;
}

void MatterLight::printOnboarding() const {
  ESP_LOGI(kTag, "Manual: %s", kManualCode);
  ESP_LOGI(kTag, "QR    : %s", kQrUrl);
}

device_common::MatterStatus MatterLight::getStatus() const {
  return device_common::matterStatus();
}

bool MatterLight::isCommissioned() const { return getStatus().commissioned; }

bool MatterLight::setLightState(bool on) {
  return setOnOffAttr(ep_light_, on);
}

bool MatterLight::setSwitchState(bool on) {
  return setOnOffAttr(ep_plugin_, on);
}

bool MatterLight::setNightState(bool on) {
  return !ep_night_ || setOnOffAttr(ep_night_, on);
}

bool MatterLight::openCommissioningWindow(uint16_t timeout_seconds) {
  if (!device_common::openCommissioningWindow(timeout_seconds)) return false;
  printOnboarding();
  return true;
}

void MatterLight::decommission() { device_common::factoryReset(); }

void MatterLight::listFabrics() const {
  chip::DeviceLayer::StackLock lock;
  auto& table = chip::Server::GetInstance().GetFabricTable();
  ESP_LOGI(kTag, "Fabrics (%u):", static_cast<unsigned>(table.FabricCount()));
  for (const auto& fabric : table) {
    const auto label_span = fabric.GetFabricLabel();
    char label[34] = {};
    const size_t length = std::min(label_span.size(), sizeof(label) - 1);
    memcpy(label, label_span.data(), length);
    ESP_LOGI(kTag,
             "  index=%u nodeId=0x%016" PRIX64 " fabricId=0x%016" PRIX64
             " vendorId=0x%04X label='%s'",
             fabric.GetFabricIndex(), fabric.GetNodeId(), fabric.GetFabricId(),
             fabric.GetVendorId(), label);
  }
}

bool MatterLight::removeFabric(uint8_t fabric_index) {
  return device_common::removeFabric(fabric_index);
}

bool MatterLight::setEndpointLabel(esp_matter::endpoint_t* endpoint,
                                   const char* label) {
  auto* descriptor =
      esp_matter::cluster::get(endpoint, chip::app::Clusters::Descriptor::Id);
  if (esp_matter::cluster::descriptor::feature::tag_list::add(descriptor) !=
      ESP_OK) {
    return false;
  }
  chip::app::DataModel::Provider::SemanticTag tag{};
  tag.mfgCode.SetNull();
  tag.namespaceID = 0x43;
  tag.tag = 0x08;
  tag.label.Emplace().SetNonNull(chip::CharSpan::fromCharString(label));
  return esp_matter::endpoint::set_semantic_tags(endpoint, &tag, 1) == ESP_OK;
}

bool MatterLight::setOnOffAttr(esp_matter::endpoint_t* endpoint, bool on) {
  if (!endpoint) return false;
  if (started_) {
    return device_common::reportOnOff(esp_matter::endpoint::get_id(endpoint),
                                      on);
  }
  auto* cluster =
      esp_matter::cluster::get(endpoint, chip::app::Clusters::OnOff::Id);
  if (!cluster) return false;
  auto* attribute = esp_matter::attribute::get(
      cluster, chip::app::Clusters::OnOff::Attributes::OnOff::Id);
  if (!attribute) return false;
  auto value = esp_matter_bool(on);
  const auto error = esp_matter::attribute::set_val(attribute, &value, false);
  return error == ESP_OK || error == ESP_ERR_NOT_FINISHED;
}

bool MatterLight::enqueue(const Event& input) {
  auto event = input;
  event.source = RequestSource::kMatter;
  event.operation_id = LightHistory::instance().nextOperation();
  auto log = [&](HistoryKind kind) {
    LightHistory::instance().append({esp_timer_get_time() / 1000, 0, event.operation_id, 0,
                                     kind, event.source, static_cast<uint8_t>(event.target), static_cast<uint8_t>(event.action)});
  };
  log(HistoryKind::kAccepted);
  if (!queue_ || xQueueSend(queue_, &event, 0) != pdTRUE) {
    log(HistoryKind::kRejected);
    ESP_LOGE(kTag, "request queue full; request rejected");
    return false;
  }
  ESP_LOGI(kTag, "Queued target=%u action=%u",
           static_cast<unsigned>(event.target), static_cast<unsigned>(event.action));
  return true;
}

LightRequest::Target MatterLight::targetForEndpoint(uint16_t endpoint_id) const {
  if (endpoint_id == esp_matter::endpoint::get_id(ep_light_)) return LightRequest::Target::kLight;
  if (endpoint_id == esp_matter::endpoint::get_id(ep_plugin_)) return LightRequest::Target::kSwitch;
  return LightRequest::Target::kNight;
}

void MatterLight::InvokeCommand(HandlerContext& context) {
  auto* owner = findOwnerByEndpoint(context.mRequestPath.mEndpointId);
  if (owner != this) return;

  // Preserve the SDK's standard responses and lighting-feature side effects,
  // but capture the intent BEFORE its "already ON/OFF" short circuit. The
  // resulting attribute callback must not enqueue the same operation twice.
  chip::TLV::TLVReader reader;
  reader.Init(context.mPayload);
  auto accept = [&](LightRequest::Action action) {
    using chip::Protocols::InteractionModel::Status;
    auto* command = esp_matter::command::get(context.mRequestPath.mEndpointId,
                                             context.mRequestPath.mClusterId, context.mRequestPath.mCommandId);
    auto callback = command ? esp_matter::command::get_callback(command) : nullptr;
    if (!callback) {
      context.mCommandHandler.AddStatus(context.mRequestPath, Status::Failure);
      return;
    }
    if (!enqueue({targetForEndpoint(context.mRequestPath.mEndpointId), action})) {
      context.mCommandHandler.AddStatus(context.mRequestPath, Status::Busy);
      return;
    }
    suppress_attribute_requests_ = true;
    callback(context.mRequestPath, reader, &context.mCommandHandler);
    suppress_attribute_requests_ = false;
  };
  using namespace chip::app::Clusters::OnOff::Commands;
  HandleCommand<On::DecodableType>(context, [&](auto&, const auto&) { accept(LightRequest::Action::kOn); });
  HandleCommand<Off::DecodableType>(context, [&](auto&, const auto&) { accept(LightRequest::Action::kOff); });
  HandleCommand<Toggle::DecodableType>(context, [&](auto&, const auto&) { accept(LightRequest::Action::kToggle); });
}

esp_err_t MatterLight::attrCb(esp_matter::attribute::callback_type_t type,
                              uint16_t endpoint_id, uint32_t cluster_id,
                              uint32_t attribute_id, esp_matter_attr_val_t* val,
                              void*) {
  if (type != esp_matter::attribute::PRE_UPDATE || !val ||
      cluster_id != chip::app::Clusters::OnOff::Id ||
      attribute_id != chip::app::Clusters::OnOff::Attributes::OnOff::Id) return ESP_OK;
  auto* self = findOwnerByEndpoint(endpoint_id);
  if (!self || self->suppress_attribute_requests_) return ESP_OK;
  // Attribute writes and SDK features (scenes/timed commands) use the same
  // queue. Reject before mutation when full, instead of silently losing work.
  return self->enqueue({self->targetForEndpoint(endpoint_id),
                        val->val.b ? LightRequest::Action::kOn : LightRequest::Action::kOff})
             ? ESP_OK
             : ESP_ERR_NO_MEM;
}

MatterLight*& MatterLight::instance(size_t index) {
  static MatterLight* instances[kMaxInstances]{};
  return instances[index];
}

bool MatterLight::registerInstance(MatterLight* self) {
  for (size_t index = 0; index < kMaxInstances; ++index) {
    if (!instance(index)) {
      instance(index) = self;
      return true;
    }
  }
  return false;
}

MatterLight* MatterLight::findOwnerByEndpoint(uint16_t endpoint_id) {
  for (size_t index = 0; index < kMaxInstances; ++index) {
    MatterLight* candidate = instance(index);
    if (!candidate) continue;
    if (candidate->ep_light_ &&
        esp_matter::endpoint::get_id(candidate->ep_light_) == endpoint_id) {
      return candidate;
    }
    if (candidate->ep_plugin_ &&
        esp_matter::endpoint::get_id(candidate->ep_plugin_) == endpoint_id) {
      return candidate;
    }
    if (candidate->ep_night_ &&
        esp_matter::endpoint::get_id(candidate->ep_night_) == endpoint_id) {
      return candidate;
    }
  }
  return nullptr;
}
