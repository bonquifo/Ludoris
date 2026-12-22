#pragma once
#include "capability_registry.h"
#include "gpu_collector.h"
#include "providers.h"

namespace ludoris::inventory {

struct CapabilityProbeRequest {
    std::optional<std::string> selectedAdapterKey;  // adapter whose NVML device is probed; default: first mapped NVIDIA adapter
    std::wstring storagePath;                       // path whose storage link is probed (game exe or system drive)
    std::int64_t nowUtcMicros = 0;
};

// Probes every capability id once (never in a loop). `gpus` must come from collectGpus() with the same providers.
CapabilityRegistry probeCapabilities(const HardwareProviders& providers, const GpuCollection& gpus, const CapabilityProbeRequest& request);

// Combines per-metric results into one capability status: Ok only when every metric is Ok; otherwise the first
// non-Ok status, with the failing metric ids and reasons listed.
Capability combineMetricStatuses(std::string id, const NvmlSample& sample, std::initializer_list<GpuMetric> metrics, std::int64_t nowUtcMicros);

}  // namespace ludoris::inventory
