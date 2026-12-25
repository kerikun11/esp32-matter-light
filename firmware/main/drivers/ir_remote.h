/**
 * SPDX-License-Identifier: LGPL-2.1
 * @copyright 2025 Ryotaro Onuki
 */
#pragma once

#include <driver/gpio.h>
#include <driver/rmt_encoder.h>
#include <driver/rmt_tx.h>
#include <freertos/FreeRTOS.h>

#include "drivers/ir_capture.h"

// Only the app task calls these methods; the GPIO ISR only updates capture_.
class IRRemote {
 public:
  IRRemote() = default;
  IRRemote(const IRRemote&) = delete;
  IRRemote& operator=(const IRRemote&) = delete;

  void begin(int tx, int rx);
  void clear();
  bool receive(IrData& data);
  esp_err_t send(const IrData& data);
  static void print(const IrData& data, const char* label = nullptr);

 private:
  rmt_channel_handle_t tx_channel_ = nullptr;
  rmt_encoder_handle_t tx_encoder_ = nullptr;
  gpio_num_t pin_rx_ = GPIO_NUM_NC;
  IrCapture capture_;
  int64_t receive_after_us_ = 0;
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

  static void IRAM_ATTR isrEntryPoint(void* this_ptr);
};
