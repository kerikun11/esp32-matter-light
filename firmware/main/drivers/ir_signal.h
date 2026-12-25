#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

using IrData = std::vector<uint16_t>;
constexpr size_t kIrMaxIntervals = 800;
constexpr size_t kIrMinIntervals = 8;

// A complete active-low receiver frame starts and ends with a mark.
bool isValidIrData(const IrData& data);
bool isIrDataEqual(const IrData& a, const IrData& b);
