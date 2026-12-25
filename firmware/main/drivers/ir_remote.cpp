#include "drivers/ir_remote.h"

#include <esp_intr_alloc.h>
#include <esp_timer.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>
#include <soc/soc_caps.h>

#include <cstdio>

#include "device_common/system/app_log.h"
#include "drivers/ir_waveform.h"

void IRRemote::begin(int tx, int rx) {
  pin_rx_ = static_cast<gpio_num_t>(rx);
  clear();

  rmt_tx_channel_config_t tx_cfg = {};
  tx_cfg.gpio_num = static_cast<gpio_num_t>(tx);
  tx_cfg.clk_src = RMT_CLK_SRC_DEFAULT;
  tx_cfg.resolution_hz = 1'000'000;
  // Reserve one block so the status LED can keep its own RMT channel.
  tx_cfg.mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL;
  tx_cfg.trans_queue_depth = 1;
  ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_cfg, &tx_channel_));
  rmt_carrier_config_t carrier = {};
  carrier.frequency_hz = 38'000;
  carrier.duty_cycle = 1.0f / 3.0f;
  ESP_ERROR_CHECK(rmt_apply_carrier(tx_channel_, &carrier));
  rmt_copy_encoder_config_t encoder_cfg = {};
  ESP_ERROR_CHECK(rmt_new_copy_encoder(&encoder_cfg, &tx_encoder_));
  ESP_ERROR_CHECK(rmt_enable(tx_channel_));

  gpio_config_t rx_cfg = {};
  rx_cfg.pin_bit_mask = 1ULL << pin_rx_;
  rx_cfg.mode = GPIO_MODE_INPUT;
  rx_cfg.intr_type = GPIO_INTR_ANYEDGE;
  ESP_ERROR_CHECK(gpio_config(&rx_cfg));

  const esp_err_t result = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  if (result != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(result);
  ESP_ERROR_CHECK(gpio_isr_handler_add(pin_rx_, isrEntryPoint, this));
}

void IRRemote::clear() {
  portENTER_CRITICAL(&mux_);
  const int64_t now = esp_timer_get_time();
  capture_.reset(now < receive_after_us_ ? receive_after_us_ : now);
  portEXIT_CRITICAL(&mux_);
}

bool IRRemote::receive(IrData& data) {
  portENTER_CRITICAL(&mux_);
  const bool ready = capture_.ready(esp_timer_get_time());
  portEXIT_CRITICAL(&mux_);
  if (!ready) return false;
  // The ISR ignores a ready frame. Allocate/copy outside the critical section.
  data.assign(capture_.data(), capture_.data() + capture_.size());
  clear();
  return true;
}

void IRRemote::isrEntryPoint(void* this_ptr) {
  auto& self = *static_cast<IRRemote*>(this_ptr);
  portENTER_CRITICAL_ISR(&self.mux_);
  self.capture_.onEdge(esp_timer_get_time(), gpio_ll_get_level(&GPIO, self.pin_rx_));
  portEXIT_CRITICAL_ISR(&self.mux_);
}

esp_err_t IRRemote::send(const IrData& data) {
  if (!isValidIrData(data)) return ESP_ERR_INVALID_ARG;
  if (!tx_channel_ || !tx_encoder_) return ESP_ERR_INVALID_STATE;
  const auto symbols = makeIrWaveform(data);
  esp_err_t result = gpio_intr_disable(pin_rx_);
  if (result != ESP_OK) return result;
  portENTER_CRITICAL(&mux_);
  capture_.disable();
  portEXIT_CRITICAL(&mux_);

  rmt_transmit_config_t config = {};
  result = rmt_transmit(tx_channel_, tx_encoder_, symbols.data(),
                        symbols.size() * sizeof(symbols[0]), &config);
  if (result == ESP_OK) {
    // Keep symbols alive until completion. No CPU-wide interrupt masking.
    result = rmt_tx_wait_all_done(tx_channel_, -1);
    if (result != ESP_OK) {
      // Stop hardware before releasing its payload, even on driver errors.
      ESP_ERROR_CHECK(rmt_disable(tx_channel_));
      ESP_ERROR_CHECK(rmt_enable(tx_channel_));
    }
  }

  portENTER_CRITICAL(&mux_);
  // Also reject the receiver module's trailing edges after our own signal.
  receive_after_us_ = esp_timer_get_time() + IrCapture::kQuietUs;
  capture_.reset(receive_after_us_);
  portEXIT_CRITICAL(&mux_);
  const esp_err_t rx_result = gpio_intr_enable(pin_rx_);  // clears pending edges
  return result == ESP_OK ? rx_result : result;
}

void IRRemote::print(const IrData& data, const char* label) {
  if (label)
    LOGI("[IR] Raw Data (size: %zu) %s", data.size(), label);
  else
    LOGI("[IR] Raw Data (size: %zu)", data.size());
  for (size_t i = 0; i < data.size(); ++i) {
    printf("%d", data[i]);
    if (i != data.size() - 1) printf(",");
  }
  printf("\n");
}
