#include "drivers/ir_signal.h"

#include <algorithm>

bool isValidIrData(const IrData& data) {
  return data.size() >= kIrMinIntervals && data.size() < kIrMaxIntervals &&
         data.size() % 2 == 1 &&
         std::all_of(data.begin(), data.end(), [](uint16_t value) { return value != 0; });
}

bool isIrDataEqual(const IrData& a, const IrData& b) {
  if (!isValidIrData(a) || !isValidIrData(b) || a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const int difference = static_cast<int>(a[i]) - b[i];
    // Preserve the learned-signal comparison's 50% tolerance without floats.
    if (difference * 2 > b[i] || -difference * 2 > b[i]) return false;
  }
  return true;
}
