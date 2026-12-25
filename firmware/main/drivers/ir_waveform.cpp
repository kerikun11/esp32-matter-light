#include "drivers/ir_waveform.h"

std::vector<rmt_symbol_word_t> makeIrWaveform(
    const IrData& data) {
  std::vector<rmt_symbol_word_t> symbols;
  symbols.reserve(data.size() / 2 + 1);
  bool second = false;
  for (size_t i = 0; i < data.size(); ++i) {
    uint32_t remaining = data[i];
    while (remaining) {
      const uint16_t duration = remaining > 32767 ? 32767 : remaining;
      if (!second) {
        symbols.push_back({});
        symbols.back().duration0 = duration;
        symbols.back().level0 = !(i & 1);
      } else {
        symbols.back().duration1 = duration;
        symbols.back().level1 = !(i & 1);
      }
      second = !second;
      remaining -= duration;
    }
  }
  // A zero duration terminates transmission; the unused half remains zero.
  return symbols;
}
