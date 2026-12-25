#pragma once

#include "device_common/storage/nvs_store.h"
#include "drivers/ir_signal.h"

// Preserve the existing NVS blob format. Failed reads leave the output intact.
bool loadIrData(NvsStore& storage, const char* key, IrData& data);
bool saveIrData(NvsStore& storage, const char* key, const IrData& data);
