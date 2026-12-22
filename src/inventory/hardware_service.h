#pragma once
// HardwareService (requirement H1): one-shot inventory snapshots, adapter listing, capability probing and plain-language
// explanations. Nothing here polls: every call does its work once, on request. Snapshots are returned to the caller;
// persisting them is the application layer's job.
#include "capability_registry.h"
#include "gpu_collector.h"
#include "providers.h"
#include "system_capability_environment.h"

#include <filesystem>
#include <mutex>
#include <optional>

namespace ludoris::inventory {

struct SnapshotOptions {
    // Game executable (or any path on its install volume). When set, storage is mapped for that path only;
    // otherwise every local fixed volume is described.
    std::optional<std::filesystem::path> gameExecutablePath;
    // Stable adapter key ("pci:0000:01:00.0") of the adapter selected for capture. Marks GpuInfo::selectedForCapture
    // and picks the NVML device used by the capability probes.
    std::optional<std::string> selectedAdapterKey;
};

class HardwareService {
public:
    explicit HardwareService(HardwareProviders providers);

    // Real providers for this machine (Win32, DXGI/D3DKMT, SMBIOS, NVML, PDH, CfgMgr32).
    static HardwareProviders makeSystemProviders(const EnvironmentConfig& config = {});
    static HardwareService createDefault(const EnvironmentConfig& config = {}) { return HardwareService(makeSystemProviders(config)); }

    Result<HardwareSnapshot> snapshot(const SnapshotOptions& options = {});

    // All hardware adapters (software adapters excluded), every NVIDIA card included, with mapping quality.
    Result<std::vector<GpuInfo>> listAdapters(const std::optional<std::string>& selectedAdapterKey = std::nullopt);

    // The LUID changes across reboots; the PCI-address key does not. Re-resolves a stored key against the adapters
    // present now. NotFound when no adapter has that key.
    Result<GpuInfo> resolveAdapterByKey(std::string_view adapterKey);

    // Probes every capability once and caches the result for explainUnavailable().
    CapabilityRegistry probeCapabilities(const SnapshotOptions& options = {});

    // Plain-language meaning, the latest probe result and supported remediation. NotFound for an unknown id.
    Result<CapabilityExplanation> explainUnavailable(std::string_view capabilityId);

    // The NVML provider, for the sensor sampler (INvmlProvider::sample is cheap and meant for ~1 Hz use).
    const std::shared_ptr<INvmlProvider>& nvml() const { return providers_.nvml; }

private:
    CapabilityRegistry probeAndCache(const GpuCollection& gpus, const SnapshotOptions& options);

    HardwareProviders providers_;
    std::mutex mutex_;
    std::optional<CapabilityRegistry> lastCapabilities_;
};

}  // namespace ludoris::inventory
