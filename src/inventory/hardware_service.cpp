#include "hardware_service.h"

#include "form_factor.h"
#include "smbios_parser.h"

#include "../platform/qpc.h"
#include "../platform/uuid_gen.h"
#include "capability_probes.h"
#include "cpu_arch_table.h"
#include "cpu_probe.h"
#include "display_probe.h"
#include "dxgi_provider.h"
#include "gpu_collector.h"
#include "adapter_mapping.h"
#include "memory_probe.h"
#include "nvml/nvml_library.h"
#include "os_probe.h"
#include "storage_probe.h"
#include "text_util.h"

#include <windows.h>

namespace ludoris::inventory {

namespace {

std::wstring defaultStoragePath() {
    wchar_t buf[8];
    const DWORD n = GetEnvironmentVariableW(L"SystemDrive", buf, static_cast<DWORD>(std::size(buf)));
    if (n >= 2 && n < std::size(buf)) return std::wstring(buf, n) + L"\\";
    return L"C:\\";
}

std::wstring storagePathFor(const SnapshotOptions& o) {
    return o.gameExecutablePath ? o.gameExecutablePath->wstring() : defaultStoragePath();
}

void addNote(std::string& note, const std::string& part) {
    if (!note.empty()) note += " | ";
    note += part;
}

}  // namespace

HardwareProviders HardwareService::makeSystemProviders(const EnvironmentConfig& config) {
    HardwareProviders p;
    p.cpu = std::make_shared<CpuProbe>();
    p.memoryCounters = std::make_shared<SystemMemoryCounters>();
    p.smbios = std::make_shared<SystemSmbiosSource>();
    p.storage = std::make_shared<StorageProbe>();
    p.display = std::make_shared<DisplayProbe>();
    p.os = std::make_shared<OsProbe>();
    p.dxgi = std::make_shared<DxgiAdapterProvider>();
    p.nvml = std::make_shared<nvml::NvmlProvider>();
    p.environment = std::make_shared<SystemCapabilityEnvironment>(config);
    p.power = std::make_shared<SystemPowerProbe>();
    return p;
}

HardwareService::HardwareService(HardwareProviders providers) : providers_(std::move(providers)) {}

CapabilityRegistry HardwareService::probeAndCache(const GpuCollection& gpus, const SnapshotOptions& options) {
    CapabilityProbeRequest req;
    req.selectedAdapterKey = options.selectedAdapterKey;
    req.storagePath = storagePathFor(options);
    req.nowUtcMicros = utcNowMicros();
    CapabilityRegistry reg = ludoris::inventory::probeCapabilities(providers_, gpus, req);
    std::lock_guard lock(mutex_);
    lastCapabilities_ = reg;
    return reg;
}

CapabilityRegistry HardwareService::probeCapabilities(const SnapshotOptions& options) {
    const GpuCollection gpus = collectGpus(providers_, options.selectedAdapterKey);
    return probeAndCache(gpus, options);
}

Result<HardwareSnapshot> HardwareService::snapshot(const SnapshotOptions& options) {
    HardwareSnapshot s;
    s.id = newId<SnapshotTag>();
    s.collectedUtc = UtcMicros{utcNowMicros()};
    std::string note = "Collected on request at snapshot time; nothing is polled";

    // OS and confounders.
    if (auto os = providers_.os->query()) {
        s.osBuild = os.value().build;
        if (os.value().displayVersion.hasValue()) s.driverVersions["os.display_version"] = *os.value().displayVersion.value;
        s.driverVersions["os.hardware_accelerated_gpu_scheduling"] =
            os.value().hagsState.hasValue() ? *os.value().hagsState.value : "unknown (" + os.value().hagsState.reason + ")";
        addNote(note, "OS: RtlGetVersion + registry UBR/DisplayVersion; HAGS (HwSchMode) recorded as a confounder in driverVersions");
    } else {
        addNote(note, "OS version unavailable: " + os.error().userMessage);
    }

    // CPU.
    if (auto cpu = providers_.cpu->query()) {
        s.cpu = std::move(cpu.value());
        addNote(note, "CPU: GetLogicalProcessorInformationEx (all processor groups) + CPUID + " + std::string(kCpuArchTableVersion) + "; nominal MHz is the registry-reported value, not a measured clock; cache sizes are per instance");
    } else {
        const std::string why = "CPU information unavailable: " + cpu.error().userMessage;
        s.cpu.microarchitecture = Measured<std::string>::missing(MetricStatus::NotCollected, why);
        s.cpu.l1dBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, why);
        s.cpu.l2Bytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, why);
        s.cpu.l3Bytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, why);
        s.cpu.nominalMhz = Measured<double>::missing(MetricStatus::NotCollected, why);
        addNote(note, why);
    }

    // Memory.
    {
        const auto counters = providers_.memoryCounters->query();
        const auto raw = providers_.smbios->readRawTable();
        std::string smbiosNote;
        s.memory = buildMemoryInfo(counters, raw, smbiosNote);
        s.platform = buildPlatformInfo(raw);
        addNote(note, "Memory: GlobalMemoryStatusEx/GetPerformanceInfo at snapshot time (volatile); " + smbiosNote + "; channel mode is not verifiable");
    }

    // Desktop or laptop.
    {
        std::optional<std::uint8_t> chassis;
        if (const auto raw = providers_.smbios->readRawTable()) {
            if (const auto parsed = parseSmbiosRawFirmwareTable(raw.value())) chassis = parsed.value().chassisType;
        }
        const auto battery = providers_.power ? providers_.power->batteryPresent()
                                              : Measured<bool>::missing(MetricStatus::NotCollected, "no power probe");
        s.formFactor = formFactorFrom(chassis, battery);
    }

    // Storage.
    if (options.gameExecutablePath) {
        auto st = providers_.storage->describePath(options.gameExecutablePath->wstring());
        if (st) {
            s.storage.push_back(std::move(st.value()));
            addNote(note, "Storage: path -> volume -> disk extents -> device descriptor/geometry; PCIe link from CfgMgr32 for NVMe");
        } else {
            addNote(note, "Storage mapping for the selected path failed: " + st.error().userMessage);
        }
    } else {
        s.storage = providers_.storage->describeFixedVolumes();
        addNote(note, "Storage: all local fixed volumes (no game path given)");
    }

    // Displays.
    if (auto d = providers_.display->query()) {
        s.displays = std::move(d.value());
        addNote(note, "Displays: QueryDisplayConfig (active paths) + DXGI output color space");
    } else {
        addNote(note, "Displays unavailable: " + d.error().userMessage);
    }

    // GPUs.
    const GpuCollection gpus = collectGpus(providers_, options.selectedAdapterKey);
    s.gpus = gpus.gpus;
    if (gpus.dxgiAvailable) {
        std::string g = "GPUs: DXGI (IDXGIFactory6) + D3DKMT PCI address; " + std::to_string(gpus.excludedSoftwareAdapters) + " software adapter(s) excluded";
        if (gpus.nvml.status == MetricStatus::Ok)
            g += "; NVML " + gpus.nvml.nvmlVersion + " (driver " + gpus.nvml.driverVersion + ") for NVIDIA adapters";
        else
            g += "; NVML unavailable: " + gpus.nvml.reason;
        addNote(note, g);
    } else {
        addNote(note, "GPUs unavailable: " + gpus.dxgiProblem);
    }
    if (gpus.nvml.status == MetricStatus::Ok) {
        s.driverVersions["nvidia.driver"] = gpus.nvml.driverVersion;
        s.driverVersions["nvidia.nvml"] = gpus.nvml.nvmlVersion;
    }
    for (const auto& [key, version] : gpus.umdVersions) s.driverVersions["gpu." + key + ".umd"] = version;
    for (const auto& [key, state] : gpus.hagsStates) s.driverVersions["gpu." + key + ".hags"] = state;
    if (options.selectedAdapterKey && !findAdapterByKey(gpus.gpus, *options.selectedAdapterKey))
        addNote(note, "The selected adapter key " + *options.selectedAdapterKey + " is not present in this snapshot");

    // Capabilities.
    const CapabilityRegistry caps = probeAndCache(gpus, options);
    s.capabilityStatuses = caps.statuses();
    addNote(note, "Capabilities probed once at snapshot time (PDH enumeration, token facts, file checks); none is run or started");

    s.freshnessNote = note;
    return s;
}

Result<std::vector<GpuInfo>> HardwareService::listAdapters(const std::optional<std::string>& selectedAdapterKey) {
    GpuCollection c = collectGpus(providers_, selectedAdapterKey);
    if (!c.dxgiAvailable)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "Graphics adapters could not be listed.", c.dxgiProblem);
    return std::move(c.gpus);
}

Result<GpuInfo> HardwareService::resolveAdapterByKey(std::string_view key) {
    auto list = listAdapters(std::string(key));
    if (!list) return list.error();
    if (const GpuInfo* g = findAdapterByKey(list.value(), key)) return *g;
    return makeError(ErrorCode::NotFound, Subsystem::Inventory, "That graphics adapter is not present on this PC right now.",
                     "no adapter has key " + std::string(key), false,
                     "Choose an adapter again; the saved one may have been removed or moved to a different PCIe slot.");
}

Result<CapabilityExplanation> HardwareService::explainUnavailable(std::string_view id) {
    const CapabilityText* text = findCapabilityText(id);
    if (!text) return makeError(ErrorCode::NotFound, Subsystem::Inventory, "Unknown capability id.", "capability '" + std::string(id) + "' is not registered");
    std::optional<CapabilityRegistry> cached;
    {
        std::lock_guard lock(mutex_);
        cached = lastCapabilities_;
    }
    if (!cached) cached = probeCapabilities();
    CapabilityExplanation e;
    e.id = std::string(text->id);
    e.title = std::string(text->title);
    e.meaning = std::string(text->meaning);
    if (const Capability* c = cached->find(id)) {
        e.status = c->status;
        e.reason = c->reason;
        e.remediation = c->remediation;
        e.probedAtUtc = c->probedAtUtc;
    } else {
        e.reason = "this capability has not been probed";
        e.remediation = std::string(text->remediation);
    }
    return e;
}

}  // namespace ludoris::inventory
