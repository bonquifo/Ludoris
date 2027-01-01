#pragma once
// RAII access to NVML. The library is loaded dynamically (never linked), its Authenticode signer is verified as NVIDIA
// before it is loaded, and nvmlInit_v2 / nvmlShutdown are paired by NvmlLibrary. No CUDA context is created and no GPU
// load is generated: only read-only query calls are made.
#include "../providers.h"
#include "nvml_api.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <windows.h>

namespace ludoris::inventory::nvml {

// Resolved entry points. nullptr means "this NVML build does not export it" and maps to Unsupported statuses.
// Only init, shutdown and getCount are mandatory.
struct NvmlApi {
    PFN_nvmlInit_v2 init = nullptr;
    PFN_nvmlShutdown shutdown = nullptr;
    PFN_nvmlDeviceGetCount_v2 getCount = nullptr;

    PFN_nvmlDeviceGetHandleByIndex_v2 getHandleByIndex = nullptr;
    PFN_nvmlSystemGetDriverVersion getDriverVersion = nullptr;
    PFN_nvmlSystemGetNVMLVersion getNvmlVersion = nullptr;
    PFN_nvmlDeviceGetName getName = nullptr;
    PFN_nvmlDeviceGetUUID getUuid = nullptr;
    PFN_nvmlDeviceGetPciInfo_v3 getPciInfo = nullptr;
    PFN_nvmlDeviceGetMemoryInfo getMemoryInfo = nullptr;
    PFN_nvmlDeviceGetMemoryInfo_v2 getMemoryInfoV2 = nullptr;
    PFN_nvmlDeviceGetUtilizationRates getUtilizationRates = nullptr;
    PFN_nvmlDeviceGetTemperatureV getTemperatureV = nullptr;
    PFN_nvmlDeviceGetTemperature getTemperature = nullptr;            // deprecated fallback
    PFN_nvmlDeviceGetClockInfo getClockInfo = nullptr;
    PFN_nvmlDeviceGetMaxClockInfo getMaxClockInfo = nullptr;
    PFN_nvmlDeviceGetPowerUsage getPowerUsage = nullptr;
    PFN_nvmlDeviceGetEnforcedPowerLimit getEnforcedPowerLimit = nullptr;
    PFN_nvmlDeviceGetNumFans getNumFans = nullptr;
    PFN_nvmlDeviceGetPowerManagementDefaultLimit getDefaultPowerLimit = nullptr;
    PFN_nvmlDeviceGetBAR1MemoryInfo getBar1MemoryInfo = nullptr;
    PFN_nvmlDeviceGetCurrentClocksEventReasons getClocksEventReasons = nullptr;
    PFN_nvmlDeviceGetCurrentClocksThrottleReasons getClocksThrottleReasons = nullptr;  // deprecated fallback
    PFN_nvmlDeviceGetCurrPcieLinkGeneration getCurrPcieGen = nullptr;
    PFN_nvmlDeviceGetCurrPcieLinkWidth getCurrPcieWidth = nullptr;
    PFN_nvmlDeviceGetMaxPcieLinkGeneration getMaxPcieGen = nullptr;
    PFN_nvmlDeviceGetMaxPcieLinkWidth getMaxPcieWidth = nullptr;
    PFN_nvmlDeviceGetPcieThroughput getPcieThroughput = nullptr;
    PFN_nvmlDeviceGetGraphicsRunningProcesses_v3 getGraphicsProcesses = nullptr;

    bool hasMandatory() const { return init && shutdown && getCount; }
};

class NvmlDevice {
public:
    NvmlDevice(const NvmlApi& api, nvmlDevice_t handle, unsigned index) : api_(&api), handle_(handle), index_(index) {}

    unsigned index() const { return index_; }
    NvmlDeviceInfo queryInfo() const;
    NvmlSample sample(const NvmlSampleOptions& options = {}) const;
    Measured<bool> probeProcessMemory() const;

private:
    const NvmlApi* api_;
    nvmlDevice_t handle_;
    unsigned index_;
};

class NvmlLibrary;
struct NvmlLoadOutcome {
    std::unique_ptr<NvmlLibrary> library;  // null when NVML is not usable
    NvmlRuntimeInfo info;                  // always filled; status says why the library is or is not usable
};

class NvmlLibrary {
public:
    // Production path: System32 first (LOAD_LIBRARY_SEARCH_SYSTEM32), then %ProgramW6432%\NVIDIA Corporation\NVSMI.
    // Each candidate is signature-checked (signer must be NVIDIA) before it is loaded.
    static NvmlLoadOutcome load();
    // Initialises NVML through an already-resolved entry-point table (no DLL involved); used by tests.
    static NvmlLoadOutcome initializeWithApi(const NvmlApi& api, std::string label);

    NvmlLibrary(const NvmlLibrary&) = delete;
    NvmlLibrary& operator=(const NvmlLibrary&) = delete;
    ~NvmlLibrary();

    const NvmlApi& api() const { return api_; }
    const NvmlRuntimeInfo& info() const { return info_; }
    // Handles stay valid for the lifetime of this object.
    std::vector<NvmlDevice> enumerateDevices() const;

private:
    NvmlLibrary() = default;
    HMODULE module_ = nullptr;
    NvmlApi api_;
    NvmlRuntimeInfo info_;
    bool initialized_ = false;
};

// Production INvmlProvider: loads and initialises NVML on first use, then serves cached device handles.
class NvmlProvider final : public INvmlProvider {
public:
    NvmlProvider() = default;
    // Uses an already-initialised library (tests inject one built with initializeWithApi).
    explicit NvmlProvider(NvmlLoadOutcome outcome);

    NvmlRuntimeInfo runtime() override;
    std::vector<NvmlDeviceInfo> devices() override;
    Result<NvmlSample> sample(unsigned deviceIndex, const NvmlSampleOptions& options = {}) override;
    Measured<bool> probeProcessMemory(unsigned deviceIndex) override;

private:
    void ensureLoaded();
    const NvmlDevice* find(unsigned deviceIndex) const;

    std::once_flag once_;
    NvmlLoadOutcome outcome_;
    std::vector<NvmlDevice> devices_;
};

}  // namespace ludoris::inventory::nvml
