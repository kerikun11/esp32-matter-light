#pragma once

#include <driver/rmt_types.h>

#include "drivers/ir_signal.h"

// RMT ticks are microseconds. Split long intervals without changing their level.
std::vector<rmt_symbol_word_t> makeIrWaveform(const IrData& data);
