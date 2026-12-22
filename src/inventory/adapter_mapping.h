#pragma once
// DXGI adapter <-> NVML device mapping. Pure logic over provider values (no OS calls), so every quality level can be
// exercised with injected provider data.
#include "providers.h"

#include <string_view>

namespace ludoris::inventory {

struct AdapterMapping {
    AdapterMappingQuality quality = AdapterMappingQuality::NotNvidia;
    std::optional<unsigned> nvmlIndex;  // NvmlDeviceInfo::index of the matched device
    std::string note;                   // why this quality was assigned
};

// One entry per adapter, in the same order. Software adapters must already be filtered out by the caller.
//  - not NVIDIA vendor               -> NotNvidia
//  - NVML not loaded/initialised     -> NvmlUnavailable
//  - DXGI PCI address == NVML busId  -> ExactPci
//  - else vendor+device pair unique on both sides -> VendorDeviceUnique
//  - else (two identical cards without PCI proof)  -> Ambiguous
//  - NVML lists no device for the adapter          -> NvmlUnavailable
std::vector<AdapterMapping> mapAdaptersToNvml(const std::vector<DxgiAdapterInfo>& adapters, const NvmlRuntimeInfo& runtime,
                                              const std::vector<NvmlDeviceInfo>& devices);

// The stable key for an adapter: its PCI address, or "luid:<luid>" (session-local, flagged by the caller) when the
// PCI address could not be read.
std::string adapterKeyFor(const DxgiAdapterInfo& adapter);

// Looks a stable key up in a freshly enumerated GPU list. nullptr when no adapter has that key now.
const GpuInfo* findAdapterByKey(const std::vector<GpuInfo>& gpus, std::string_view key);

}  // namespace ludoris::inventory
