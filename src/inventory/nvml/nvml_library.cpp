#include "nvml_library.h"

#include "../file_trust.h"
#include "../text_util.h"
#include "nvml_status.h"

#include <algorithm>
#include <cstring>
#include <filesystem>

namespace ludoris::inventory::nvml {

namespace {

SourceRef nvmlSource() { return SourceRef{"nvml", "", "device"}; }

template <class T>
Measured<T> missingApi(const char* function) {
    return Measured<T>::missing(MetricStatus::Unsupported, std::string(function) + " is not exported by this NVML build", nvmlSource());
}
Measured<double> missingApiD(const char* function) { return missingApi<double>(function); }

Measured<double> failed(const char* what, nvmlReturn_t ret) {
    return Measured<double>::missing(statusFromNvml(ret), nvmlFailureReason(what, ret), nvmlSource());
}
template <class T>
Measured<T> failedT(const char* what, nvmlReturn_t ret) {
    return Measured<T>::missing(statusFromNvml(ret), nvmlFailureReason(what, ret), nvmlSource());
}

Measured<double> okD(double v) { return Measured<double>::ok(v, nvmlSource()); }

std::string bufferToString(const char* buf, size_t cap) {
    size_t n = 0;
    while (n < cap && buf[n] != '\0') ++n;
    return std::string(buf, n);
}

template <class T>
void resolve(HMODULE module, const char* name, T& out) {
    out = reinterpret_cast<T>(GetProcAddress(module, name));
}

NvmlApi resolveApi(HMODULE m) {
    NvmlApi api;
    resolve(m, "nvmlInit_v2", api.init);
    resolve(m, "nvmlShutdown", api.shutdown);
    resolve(m, "nvmlDeviceGetCount_v2", api.getCount);
    resolve(m, "nvmlDeviceGetHandleByIndex_v2", api.getHandleByIndex);
    resolve(m, "nvmlSystemGetDriverVersion", api.getDriverVersion);
    resolve(m, "nvmlSystemGetNVMLVersion", api.getNvmlVersion);
    resolve(m, "nvmlDeviceGetName", api.getName);
    resolve(m, "nvmlDeviceGetUUID", api.getUuid);
    resolve(m, "nvmlDeviceGetPciInfo_v3", api.getPciInfo);
    resolve(m, "nvmlDeviceGetMemoryInfo", api.getMemoryInfo);
    resolve(m, "nvmlDeviceGetMemoryInfo_v2", api.getMemoryInfoV2);
    resolve(m, "nvmlDeviceGetUtilizationRates", api.getUtilizationRates);
    resolve(m, "nvmlDeviceGetTemperatureV", api.getTemperatureV);
    resolve(m, "nvmlDeviceGetTemperature", api.getTemperature);
    resolve(m, "nvmlDeviceGetClockInfo", api.getClockInfo);
    resolve(m, "nvmlDeviceGetMaxClockInfo", api.getMaxClockInfo);
    resolve(m, "nvmlDeviceGetPowerUsage", api.getPowerUsage);
    resolve(m, "nvmlDeviceGetEnforcedPowerLimit", api.getEnforcedPowerLimit);
    resolve(m, "nvmlDeviceGetNumFans", api.getNumFans);
    resolve(m, "nvmlDeviceGetPowerManagementDefaultLimit", api.getDefaultPowerLimit);
    resolve(m, "nvmlDeviceGetBAR1MemoryInfo", api.getBar1MemoryInfo);
    resolve(m, "nvmlDeviceGetCurrentClocksEventReasons", api.getClocksEventReasons);
    resolve(m, "nvmlDeviceGetCurrentClocksThrottleReasons", api.getClocksThrottleReasons);
    resolve(m, "nvmlDeviceGetCurrPcieLinkGeneration", api.getCurrPcieGen);
    resolve(m, "nvmlDeviceGetCurrPcieLinkWidth", api.getCurrPcieWidth);
    resolve(m, "nvmlDeviceGetMaxPcieLinkGeneration", api.getMaxPcieGen);
    resolve(m, "nvmlDeviceGetMaxPcieLinkWidth", api.getMaxPcieWidth);
    resolve(m, "nvmlDeviceGetPcieThroughput", api.getPcieThroughput);
    resolve(m, "nvmlDeviceGetGraphicsRunningProcesses_v3", api.getGraphicsProcesses);
    return api;
}

bool sameFile(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring moduleFileName(HMODULE m) {
    std::wstring buf(1024, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(m, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

std::wstring systemDirectory() {
    wchar_t buf[MAX_PATH];
    const UINT n = GetSystemDirectoryW(buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(buf, n);
}

std::wstring programW6432NvmlPath() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"ProgramW6432", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    return std::wstring(buf, n) + L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
}

// Fills driver/NVML versions after a successful init.
void fillVersions(const NvmlApi& api, NvmlRuntimeInfo& info) {
    char buf[96]{};
    if (api.getDriverVersion && api.getDriverVersion(buf, sizeof(buf)) == NVML_SUCCESS) info.driverVersion = bufferToString(buf, sizeof(buf));
    std::memset(buf, 0, sizeof(buf));
    if (api.getNvmlVersion && api.getNvmlVersion(buf, sizeof(buf)) == NVML_SUCCESS) info.nvmlVersion = bufferToString(buf, sizeof(buf));
    unsigned count = 0;
    if (api.getCount && api.getCount(&count) == NVML_SUCCESS) info.deviceCount = count;
}

}  // namespace

// ---- NvmlDevice ----------------------------------------------------------------------------------------------------

NvmlDeviceInfo NvmlDevice::queryInfo() const {
    const NvmlApi& api = *api_;
    NvmlDeviceInfo info;
    info.index = index_;

    if (!api.getName) info.name = missingApi<std::string>("nvmlDeviceGetName");
    else {
        char buf[NVML_DEVICE_NAME_V2_BUFFER_SIZE]{};
        const auto r = api.getName(handle_, buf, sizeof(buf));
        info.name = r == NVML_SUCCESS ? Measured<std::string>::ok(bufferToString(buf, sizeof(buf)), nvmlSource())
                                      : failedT<std::string>("nvmlDeviceGetName", r);
    }
    if (!api.getUuid) info.uuid = missingApi<std::string>("nvmlDeviceGetUUID");
    else {
        char buf[NVML_DEVICE_UUID_V2_BUFFER_SIZE]{};
        const auto r = api.getUuid(handle_, buf, sizeof(buf));
        info.uuid = r == NVML_SUCCESS ? Measured<std::string>::ok(bufferToString(buf, sizeof(buf)), nvmlSource())
                                      : failedT<std::string>("nvmlDeviceGetUUID", r);
    }
    if (!api.getPciInfo) {
        info.pciBusId = missingApi<std::string>("nvmlDeviceGetPciInfo_v3");
    } else {
        nvmlPciInfo_t pci{};
        const auto r = api.getPciInfo(handle_, &pci);
        if (r == NVML_SUCCESS) {
            info.pciBusId = Measured<std::string>::ok(bufferToString(pci.busId, sizeof(pci.busId)), nvmlSource());
            info.pci = PciAddress{pci.domain, pci.bus, pci.device, 0};
            // NVML reports the function inside the bus-id string; the struct has no function field.
            if (auto parsed = parsePciBusId(bufferToString(pci.busId, sizeof(pci.busId)))) info.pci = *parsed;
            info.pciVendorId = pci.pciDeviceId & 0xFFFFu;
            info.pciDeviceId = pci.pciDeviceId >> 16;
            info.pciSubsystemId = pci.pciSubSystemId;
            info.pciIdsKnown = true;
        } else {
            info.pciBusId = failedT<std::string>("nvmlDeviceGetPciInfo_v3", r);
        }
    }

    // Memory total (v2 preferred; v1 when v2 is absent or refused).
    info.totalMemoryBytes = missingApi<std::int64_t>("nvmlDeviceGetMemoryInfo_v2");
    nvmlReturn_t memRet = NVML_ERROR_NOT_SUPPORTED;
    bool memDone = false;
    if (api.getMemoryInfoV2) {
        nvmlMemory_v2_t m{};
        m.version = nvmlMemory_v2;
        memRet = api.getMemoryInfoV2(handle_, &m);
        if (memRet == NVML_SUCCESS) {
            info.totalMemoryBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(m.total), nvmlSource());
            memDone = true;
        }
    }
    if (!memDone && api.getMemoryInfo) {
        nvmlMemory_t m{};
        const auto r = api.getMemoryInfo(handle_, &m);
        if (r == NVML_SUCCESS) {
            info.totalMemoryBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(m.total), nvmlSource());
            memDone = true;
        } else if (!api.getMemoryInfoV2) {
            info.totalMemoryBytes = failedT<std::int64_t>("nvmlDeviceGetMemoryInfo", r);
        }
    }
    if (!memDone && api.getMemoryInfoV2) info.totalMemoryBytes = failedT<std::int64_t>("nvmlDeviceGetMemoryInfo_v2", memRet);

    auto maxClock = [&](nvmlClockType_t t, const char* label) -> Measured<int> {
        if (!api.getMaxClockInfo) return missingApi<int>("nvmlDeviceGetMaxClockInfo");
        unsigned mhz = 0;
        const auto r = api.getMaxClockInfo(handle_, t, &mhz);
        if (r != NVML_SUCCESS) return failedT<int>(label, r);
        return Measured<int>::ok(static_cast<int>(mhz), nvmlSource());
    };
    info.maxClockGraphicsMhz = maxClock(NVML_CLOCK_GRAPHICS, "nvmlDeviceGetMaxClockInfo(graphics)");
    info.maxClockMemoryMhz = maxClock(NVML_CLOCK_MEM, "nvmlDeviceGetMaxClockInfo(memory)");
    info.maxClockSmMhz = maxClock(NVML_CLOCK_SM, "nvmlDeviceGetMaxClockInfo(sm)");

    if (!api.getEnforcedPowerLimit) info.powerLimitMilliwatts = missingApi<std::int64_t>("nvmlDeviceGetEnforcedPowerLimit");
    else {
        unsigned mw = 0;
        const auto r = api.getEnforcedPowerLimit(handle_, &mw);
        info.powerLimitMilliwatts = r == NVML_SUCCESS ? Measured<std::int64_t>::ok(mw, nvmlSource())
                                                      : failedT<std::int64_t>("nvmlDeviceGetEnforcedPowerLimit", r);
    }

    auto uintCall = [&](auto fn, const char* label) -> Measured<int> {
        if (!fn) return missingApi<int>(label);
        unsigned v = 0;
        const auto r = fn(handle_, &v);
        if (r != NVML_SUCCESS) return failedT<int>(label, r);
        return Measured<int>::ok(static_cast<int>(v), nvmlSource());
    };
    info.pcieGenerationMax = uintCall(api.getMaxPcieGen, "nvmlDeviceGetMaxPcieLinkGeneration");
    info.pcieWidthMax = uintCall(api.getMaxPcieWidth, "nvmlDeviceGetMaxPcieLinkWidth");
    info.pcieGenerationCurrent = uintCall(api.getCurrPcieGen, "nvmlDeviceGetCurrPcieLinkGeneration");
    info.pcieWidthCurrent = uintCall(api.getCurrPcieWidth, "nvmlDeviceGetCurrPcieLinkWidth");
    info.fanCount = uintCall(api.getNumFans, "nvmlDeviceGetNumFans");

    if (!api.getDefaultPowerLimit) info.defaultPowerLimitMilliwatts = missingApi<std::int64_t>("nvmlDeviceGetPowerManagementDefaultLimit");
    else {
        unsigned mw = 0;
        const auto r = api.getDefaultPowerLimit(handle_, &mw);
        info.defaultPowerLimitMilliwatts = r == NVML_SUCCESS ? Measured<std::int64_t>::ok(mw, nvmlSource())
                                                             : failedT<std::int64_t>("nvmlDeviceGetPowerManagementDefaultLimit", r);
    }
    if (!api.getBar1MemoryInfo) info.bar1TotalBytes = missingApi<std::int64_t>("nvmlDeviceGetBAR1MemoryInfo");
    else {
        nvmlBAR1Memory_t bar1{};
        const auto r = api.getBar1MemoryInfo(handle_, &bar1);
        info.bar1TotalBytes = r == NVML_SUCCESS ? Measured<std::int64_t>::ok(static_cast<std::int64_t>(bar1.bar1Total), nvmlSource())
                                                : failedT<std::int64_t>("nvmlDeviceGetBAR1MemoryInfo", r);
    }
    return info;
}

NvmlSample NvmlDevice::sample(const NvmlSampleOptions& options) const {
    const NvmlApi& api = *api_;
    NvmlSample s;

    // Utilization (one call fills two channels).
    if (!api.getUtilizationRates) {
        s.at(GpuMetric::UtilPercent) = missingApiD("nvmlDeviceGetUtilizationRates");
        s.at(GpuMetric::MemUtilPercent) = missingApiD("nvmlDeviceGetUtilizationRates");
    } else {
        nvmlUtilization_t u{};
        const auto r = api.getUtilizationRates(handle_, &u);
        if (r == NVML_SUCCESS) {
            s.at(GpuMetric::UtilPercent) = okD(u.gpu);
            s.at(GpuMetric::MemUtilPercent) = okD(u.memory);
        } else {
            s.at(GpuMetric::UtilPercent) = failed("nvmlDeviceGetUtilizationRates", r);
            s.at(GpuMetric::MemUtilPercent) = failed("nvmlDeviceGetUtilizationRates", r);
        }
    }

    // Memory: v2 first, v1 when v2 is absent or refused (it can return NO_PERMISSION).
    {
        bool done = false;
        nvmlReturn_t v2Ret = NVML_ERROR_NOT_SUPPORTED;
        if (api.getMemoryInfoV2) {
            nvmlMemory_v2_t m{};
            m.version = nvmlMemory_v2;
            v2Ret = api.getMemoryInfoV2(handle_, &m);
            if (v2Ret == NVML_SUCCESS) {
                s.at(GpuMetric::MemUsedBytes) = okD(static_cast<double>(m.used));
                s.at(GpuMetric::MemTotalBytes) = okD(static_cast<double>(m.total));
                done = true;
            }
        }
        if (!done && api.getMemoryInfo) {
            nvmlMemory_t m{};
            const auto r = api.getMemoryInfo(handle_, &m);
            if (r == NVML_SUCCESS) {
                s.at(GpuMetric::MemUsedBytes) = okD(static_cast<double>(m.used));
                s.at(GpuMetric::MemTotalBytes) = okD(static_cast<double>(m.total));
                done = true;
            } else if (!api.getMemoryInfoV2) {
                s.at(GpuMetric::MemUsedBytes) = failed("nvmlDeviceGetMemoryInfo", r);
                s.at(GpuMetric::MemTotalBytes) = failed("nvmlDeviceGetMemoryInfo", r);
                done = true;
            }
        }
        if (!done) {
            if (api.getMemoryInfoV2) {
                s.at(GpuMetric::MemUsedBytes) = failed("nvmlDeviceGetMemoryInfo_v2", v2Ret);
                s.at(GpuMetric::MemTotalBytes) = failed("nvmlDeviceGetMemoryInfo_v2", v2Ret);
            } else {
                s.at(GpuMetric::MemUsedBytes) = missingApiD("nvmlDeviceGetMemoryInfo");
                s.at(GpuMetric::MemTotalBytes) = missingApiD("nvmlDeviceGetMemoryInfo");
            }
        }
    }

    // Temperature: nvmlDeviceGetTemperatureV preferred; the deprecated call only when the new symbol is absent
    // or this driver rejects the structure version.
    {
        bool done = false;
        if (api.getTemperatureV) {
            nvmlTemperature_t t{};
            t.version = nvmlTemperature_v1;
            t.sensorType = NVML_TEMPERATURE_GPU;
            const auto r = api.getTemperatureV(handle_, &t);
            if (r == NVML_SUCCESS) {
                s.at(GpuMetric::TemperatureC) = okD(t.temperature);
                done = true;
            } else if (r != NVML_ERROR_ARGUMENT_VERSION_MISMATCH || !api.getTemperature) {
                s.at(GpuMetric::TemperatureC) = failed("nvmlDeviceGetTemperatureV", r);
                done = true;
            }
        }
        if (!done) {
            if (api.getTemperature) {
                unsigned t = 0;
                const auto r = api.getTemperature(handle_, NVML_TEMPERATURE_GPU, &t);
                s.at(GpuMetric::TemperatureC) = r == NVML_SUCCESS ? okD(t) : failed("nvmlDeviceGetTemperature", r);
            } else {
                s.at(GpuMetric::TemperatureC) = missingApiD("nvmlDeviceGetTemperatureV");
            }
        }
    }

    auto clock = [&](GpuMetric m, nvmlClockType_t type, const char* label) {
        if (!api.getClockInfo) {
            s.at(m) = missingApiD("nvmlDeviceGetClockInfo");
            return;
        }
        unsigned mhz = 0;
        const auto r = api.getClockInfo(handle_, type, &mhz);
        s.at(m) = r == NVML_SUCCESS ? okD(mhz) : failed(label, r);
    };
    clock(GpuMetric::ClockGraphicsMhz, NVML_CLOCK_GRAPHICS, "nvmlDeviceGetClockInfo(graphics)");
    clock(GpuMetric::ClockMemoryMhz, NVML_CLOCK_MEM, "nvmlDeviceGetClockInfo(memory)");
    clock(GpuMetric::ClockSmMhz, NVML_CLOCK_SM, "nvmlDeviceGetClockInfo(sm)");

    if (!api.getPowerUsage) {
        s.at(GpuMetric::PowerMw) = missingApiD("nvmlDeviceGetPowerUsage");
    } else {
        unsigned mw = 0;
        const auto r = api.getPowerUsage(handle_, &mw);
        s.at(GpuMetric::PowerMw) = r == NVML_SUCCESS ? okD(mw) : failed("nvmlDeviceGetPowerUsage", r);
    }

    // Clock event reasons: current name first, deprecated name only when absent.
    {
        unsigned long long mask = 0;
        if (api.getClocksEventReasons) {
            const auto r = api.getClocksEventReasons(handle_, &mask);
            s.at(GpuMetric::ClockEventReasons) = r == NVML_SUCCESS ? okD(static_cast<double>(mask)) : failed("nvmlDeviceGetCurrentClocksEventReasons", r);
        } else if (api.getClocksThrottleReasons) {
            const auto r = api.getClocksThrottleReasons(handle_, &mask);
            s.at(GpuMetric::ClockEventReasons) = r == NVML_SUCCESS ? okD(static_cast<double>(mask)) : failed("nvmlDeviceGetCurrentClocksThrottleReasons", r);
        } else {
            s.at(GpuMetric::ClockEventReasons) = missingApiD("nvmlDeviceGetCurrentClocksEventReasons");
        }
    }

    auto pcie = [&](GpuMetric m, auto fn, const char* label) {
        if (!fn) {
            s.at(m) = missingApiD(label);
            return;
        }
        unsigned v = 0;
        const auto r = fn(handle_, &v);
        s.at(m) = r == NVML_SUCCESS ? okD(v) : failed(label, r);
    };
    pcie(GpuMetric::PcieGenerationCurrent, api.getCurrPcieGen, "nvmlDeviceGetCurrPcieLinkGeneration");
    pcie(GpuMetric::PcieWidthCurrent, api.getCurrPcieWidth, "nvmlDeviceGetCurrPcieLinkWidth");

    auto throughput = [&](GpuMetric m, nvmlPcieUtilCounter_t counter, const char* label) {
        if (!options.pcieThroughput) {
            s.at(m) = Measured<double>::missing(MetricStatus::NotCollected, "not requested for this sample (nvmlDeviceGetPcieThroughput blocks about 20 ms per counter)", nvmlSource());
            return;
        }
        if (!api.getPcieThroughput) {
            s.at(m) = missingApiD("nvmlDeviceGetPcieThroughput");
            return;
        }
        unsigned kb = 0;
        const auto r = api.getPcieThroughput(handle_, counter, &kb);
        s.at(m) = r == NVML_SUCCESS ? okD(kb) : failed(label, r);
    };
    throughput(GpuMetric::PcieTxKbPerS, NVML_PCIE_UTIL_TX_BYTES, "nvmlDeviceGetPcieThroughput(tx)");
    throughput(GpuMetric::PcieRxKbPerS, NVML_PCIE_UTIL_RX_BYTES, "nvmlDeviceGetPcieThroughput(rx)");
    return s;
}

Measured<bool> NvmlDevice::probeProcessMemory() const {
    const NvmlApi& api = *api_;
    if (!api.getGraphicsProcesses)
        return missingApi<bool>("nvmlDeviceGetGraphicsRunningProcesses_v3");
    unsigned count = 0;
    auto r = api.getGraphicsProcesses(handle_, &count, nullptr);
    if (r == NVML_SUCCESS)
        return Measured<bool>::missing(MetricStatus::NotCollected, "NVML lists no graphics processes on this device right now, so per-process memory could not be verified", nvmlSource());
    if (r != NVML_ERROR_INSUFFICIENT_SIZE) return failedT<bool>("nvmlDeviceGetGraphicsRunningProcesses_v3", r);
    constexpr unsigned kMaxProcesses = 512;
    std::vector<nvmlProcessInfo_t> infos(std::min(count + 8, kMaxProcesses));
    count = static_cast<unsigned>(infos.size());
    r = api.getGraphicsProcesses(handle_, &count, infos.data());
    if (r != NVML_SUCCESS) return failedT<bool>("nvmlDeviceGetGraphicsRunningProcesses_v3", r);
    for (unsigned i = 0; i < count && i < infos.size(); ++i) {
        if (infos[i].usedGpuMemory != NVML_VALUE_NOT_AVAILABLE) return Measured<bool>::ok(true, nvmlSource());
    }
    return Measured<bool>::missing(MetricStatus::Unsupported, "NVML lists processes but reports their GPU memory as not available (WDDM does not expose per-process accounting through NVML)", nvmlSource());
}

// ---- NvmlLibrary ---------------------------------------------------------------------------------------------------

NvmlLibrary::~NvmlLibrary() {
    if (initialized_ && api_.shutdown) api_.shutdown();
    if (module_) FreeLibrary(module_);
}

NvmlLoadOutcome NvmlLibrary::initializeWithApi(const NvmlApi& api, std::string label) {
    NvmlLoadOutcome out;
    out.info.libraryPath = std::move(label);
    if (!api.hasMandatory()) {
        out.info.status = MetricStatus::Unsupported;
        out.info.reason = "NVML is missing a mandatory entry point (nvmlInit_v2, nvmlShutdown or nvmlDeviceGetCount_v2)";
        return out;
    }
    const auto ret = api.init();
    if (ret != NVML_SUCCESS) {
        out.info.status = statusFromNvml(ret) == MetricStatus::Ok ? MetricStatus::Invalid : statusFromNvml(ret);
        out.info.reason = nvmlFailureReason("nvmlInit_v2", ret);
        return out;
    }
    std::unique_ptr<NvmlLibrary> lib(new NvmlLibrary());
    lib->api_ = api;
    lib->initialized_ = true;
    out.info.status = MetricStatus::Ok;
    fillVersions(api, out.info);
    lib->info_ = out.info;
    out.library = std::move(lib);
    return out;
}

NvmlLoadOutcome NvmlLibrary::load() {
    struct Candidate {
        std::wstring path;      // file to verify before loading
        bool system32Search;    // load by bare name from System32 (true) or by full path (false)
    };
    std::vector<Candidate> candidates;
    if (auto sys = systemDirectory(); !sys.empty()) candidates.push_back({sys + L"\\nvml.dll", true});
    if (auto nvsmi = programW6432NvmlPath(); !nvsmi.empty()) candidates.push_back({nvsmi, false});

    std::string firstProblem;
    MetricStatus firstProblemStatus = MetricStatus::Unsupported;
    NvmlRuntimeInfo firstProblemInfo;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (!std::filesystem::exists(c.path, ec)) {
            if (firstProblem.empty()) firstProblem = "nvml.dll not found at " + wideToUtf8(c.path);
            continue;
        }
        auto sig = verifyEmbeddedSignature(c.path);
        if (!sig || !sig.value().trusted || !signerMatches(sig.value().signer, "NVIDIA")) {
            if (firstProblem.empty() || firstProblemStatus != MetricStatus::Denied) {
                firstProblemStatus = MetricStatus::Denied;
                firstProblemInfo.libraryPath = wideToUtf8(c.path);
                firstProblemInfo.signer = sig ? sig.value().signer : std::string();
                firstProblem = "Refused to load " + wideToUtf8(c.path) + ": its Authenticode signature is not a valid NVIDIA signature (" +
                              (sig ? (sig.value().signer.empty() ? sig.value().detail : "signer '" + sig.value().signer + "'; " + sig.value().detail) : sig.error().userMessage) + ")";
            }
            continue;  // never load it; try the next documented location
        }
        HMODULE module = c.system32Search ? LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)
                                          : LoadLibraryExW(c.path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
        if (!module) {
            if (firstProblem.empty()) firstProblem = "LoadLibraryExW failed for " + wideToUtf8(c.path) + " (error " + std::to_string(GetLastError()) + ")";
            continue;
        }
        if (!sameFile(moduleFileName(module), c.path)) {
            // The loader resolved a different file than the one that was verified: do not use it.
            const std::string loaded = wideToUtf8(moduleFileName(module));
            FreeLibrary(module);
            NvmlLoadOutcome out;
            out.info.status = MetricStatus::Denied;
            out.info.reason = "Refused to use nvml.dll: the loader resolved " + loaded + " instead of the verified " + wideToUtf8(c.path);
            return out;
        }
        NvmlApi api = resolveApi(module);
        NvmlLoadOutcome out = initializeWithApi(api, wideToUtf8(c.path));
        out.info.signer = sig.value().signer;
        if (!out.library) {
            FreeLibrary(module);
            return out;
        }
        out.library->module_ = module;
        out.library->info_.signer = sig.value().signer;
        out.info.signer = sig.value().signer;
        return out;
    }
    NvmlLoadOutcome out;
    out.info = firstProblemInfo;
    out.info.status = firstProblemStatus;
    out.info.reason = firstProblem.empty() ? "NVML (nvml.dll) was not found; the NVIDIA display driver is not installed or not on this machine" : firstProblem;
    return out;
}

std::vector<NvmlDevice> NvmlLibrary::enumerateDevices() const {
    std::vector<NvmlDevice> devices;
    if (!api_.getCount || !api_.getHandleByIndex) return devices;
    unsigned count = 0;
    if (api_.getCount(&count) != NVML_SUCCESS) return devices;
    for (unsigned i = 0; i < count; ++i) {
        nvmlDevice_t handle = nullptr;
        if (api_.getHandleByIndex(i, &handle) == NVML_SUCCESS && handle) devices.emplace_back(api_, handle, i);
    }
    return devices;
}

// ---- NvmlProvider --------------------------------------------------------------------------------------------------

NvmlProvider::NvmlProvider(NvmlLoadOutcome outcome) : outcome_(std::move(outcome)) {
    std::call_once(once_, [this] {
        if (outcome_.library) devices_ = outcome_.library->enumerateDevices();
    });
}

void NvmlProvider::ensureLoaded() {
    std::call_once(once_, [this] {
        outcome_ = NvmlLibrary::load();
        if (outcome_.library) devices_ = outcome_.library->enumerateDevices();
    });
}

NvmlRuntimeInfo NvmlProvider::runtime() {
    ensureLoaded();
    return outcome_.info;
}

std::vector<NvmlDeviceInfo> NvmlProvider::devices() {
    ensureLoaded();
    std::vector<NvmlDeviceInfo> out;
    out.reserve(devices_.size());
    for (const auto& d : devices_) out.push_back(d.queryInfo());
    return out;
}

const NvmlDevice* NvmlProvider::find(unsigned deviceIndex) const {
    for (const auto& d : devices_)
        if (d.index() == deviceIndex) return &d;
    return nullptr;
}

Result<NvmlSample> NvmlProvider::sample(unsigned deviceIndex, const NvmlSampleOptions& options) {
    ensureLoaded();
    if (!outcome_.library)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "NVML is not available, so GPU sensors cannot be read.", outcome_.info.reason);
    const NvmlDevice* d = find(deviceIndex);
    if (!d) return makeError(ErrorCode::NotFound, Subsystem::Inventory, "That NVIDIA device is not known to NVML.", "device index " + std::to_string(deviceIndex));
    return d->sample(options);
}

Measured<bool> NvmlProvider::probeProcessMemory(unsigned deviceIndex) {
    ensureLoaded();
    if (!outcome_.library) return Measured<bool>::missing(outcome_.info.status == MetricStatus::Ok ? MetricStatus::Unsupported : outcome_.info.status, outcome_.info.reason, nvmlSource());
    const NvmlDevice* d = find(deviceIndex);
    if (!d) return Measured<bool>::missing(MetricStatus::Invalid, "device index " + std::to_string(deviceIndex) + " is not known to NVML", nvmlSource());
    return d->probeProcessMemory();
}

}  // namespace ludoris::inventory::nvml
