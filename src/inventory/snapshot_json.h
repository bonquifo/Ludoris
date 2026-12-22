#pragma once
#include "../domain/dto/hardware.h"

namespace ludoris::inventory {

// JSON for CLI output and exports: the DTO JSON with
//  - GPU UUIDs removed (internal only), and
//  - byte counts whose status is not Ok written as null instead of a numeric zero
//    (MemoryInfo counters, StorageInfo volume space).
nlohmann::json snapshotToJson(const HardwareSnapshot& snapshot);
nlohmann::json gpuToJson(const GpuInfo& gpu);

}  // namespace ludoris::inventory
