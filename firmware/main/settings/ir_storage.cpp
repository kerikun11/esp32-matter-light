#include "settings/ir_storage.h"

#include <utility>

bool loadIrData(NvsStore& storage, const char* key, IrData& data) {
  const size_t bytes = storage.blobSize(key);
  if (bytes < kIrMinIntervals * sizeof(uint16_t) ||
      bytes >= kIrMaxIntervals * sizeof(uint16_t) || bytes % sizeof(uint16_t)) return false;
  IrData loaded(bytes / sizeof(uint16_t));
  if (storage.readBlob(key, loaded.data(), bytes) != bytes || !isValidIrData(loaded)) return false;
  data = std::move(loaded);
  return true;
}

bool saveIrData(NvsStore& storage, const char* key, const IrData& data) {
  if (!isValidIrData(data)) return false;
  const size_t bytes = data.size() * sizeof(uint16_t);
  return storage.writeBlob(key, data.data(), bytes) == bytes;
}
