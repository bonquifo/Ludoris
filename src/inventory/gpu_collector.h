#pragma once
#include "providers.h"

#include <map>

namespace ludoris::inventory {

struct GpuCollection {
    std::vector<GpuInfo> gpus;                 // hardware adapters only, in DXGI order, all NVIDIA cards included
    std::vector<NvmlDeviceInfo> nvmlDevices;   // empty unless NVML is usable
    NvmlRuntimeInfo nvml;
    int excludedSoftwareAdapters = 0;
    bool dxgiAvailable = false;
    std::string dxgiProblem;                   // set when enumeration failed
    std::map<std::string, std::string> umdVersions;  // adapterKey -> DXGI user-mode driver version
    std::map<std::string, std::string> hagsStates;   // adapterKey -> "enabled" / "disabled" / "not supported ..."
};

// Enumerates adapters through the providers, excludes software adapters (flag or Basic Render Driver identity),
// maps NVIDIA adapters to NVML devices and fills GpuInfo with honest statuses.
GpuCollection collectGpus(const HardwareProviders& providers, const std::optional<std::string>& selectedAdapterKey);

}  // namespace ludoris::inventory
