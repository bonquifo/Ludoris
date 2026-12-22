#include "capability_probes.h"

#include "smbios_parser.h"

namespace ludoris::inventory {

namespace {

Capability make(std::string id, MetricStatus status, std::string reason, std::int64_t now) {
    Capability c;
    c.id = std::move(id);
    c.status = status;
    c.reason = std::move(reason);
    c.probedAtUtc = UtcMicros{now};
    if (status != MetricStatus::Ok) {
        if (const CapabilityText* t = findCapabilityText(c.id)) c.remediation = std::string(t->remediation);
    }
    return c;
}

}  // namespace

Capability combineMetricStatuses(std::string id, const NvmlSample& sample, std::initializer_list<GpuMetric> metrics, std::int64_t now) {
    MetricStatus status = MetricStatus::Ok;
    std::string reason;
    for (GpuMetric m : metrics) {
        const Measured<double>& v = sample.at(m);
        if (v.hasValue()) continue;
        if (status == MetricStatus::Ok) status = v.status == MetricStatus::Ok ? MetricStatus::Invalid : v.status;
        if (!reason.empty()) reason += "; ";
        reason += std::string(gpuMetricId(m)) + ": " + v.reason;
    }
    if (status == MetricStatus::Ok) reason = "NVML returned a value for every channel in this group on the probed device";
    return make(std::move(id), status, std::move(reason), now);
}

CapabilityRegistry probeCapabilities(const HardwareProviders& p, const GpuCollection& gpus, const CapabilityProbeRequest& req) {
    CapabilityRegistry reg;
    const std::int64_t now = req.nowUtcMicros;

    // ---- Adapter + NVML ----------------------------------------------------------------------------------------------
    const GpuInfo* nvidia = nullptr;       // adapter chosen for the per-feature NVML probes
    int nvidiaCount = 0;
    for (const auto& g : gpus.gpus) {
        if (!g.isNvidia) continue;
        ++nvidiaCount;
        if (req.selectedAdapterKey && g.adapterKey == *req.selectedAdapterKey) nvidia = &g;
    }
    if (!nvidia) {
        for (const auto& g : gpus.gpus) {
            if (g.isNvidia && g.nvmlIndex) {
                nvidia = &g;
                break;
            }
        }
    }
    if (!nvidia) {
        for (const auto& g : gpus.gpus) {
            if (g.isNvidia) {
                nvidia = &g;
                break;
            }
        }
    }
    if (nvidiaCount > 0)
        reg.set(make("adapter.nvidia_present", MetricStatus::Ok, std::to_string(nvidiaCount) + " NVIDIA adapter(s) found through DXGI", now));
    else
        reg.set(make("adapter.nvidia_present", gpus.dxgiAvailable ? MetricStatus::Unsupported : MetricStatus::Invalid,
                     gpus.dxgiAvailable ? "DXGI lists no NVIDIA hardware adapter" : "adapters could not be enumerated: " + gpus.dxgiProblem, now));

    const bool nvmlOk = gpus.nvml.status == MetricStatus::Ok;
    if (nvmlOk) {
        std::string reason = "NVML " + (gpus.nvml.nvmlVersion.empty() ? std::string("(version not reported)") : gpus.nvml.nvmlVersion) + " loaded from the system driver location";
        if (!gpus.nvml.signer.empty()) reason += ", signed by " + gpus.nvml.signer;
        reason += "; driver " + (gpus.nvml.driverVersion.empty() ? std::string("version not reported") : gpus.nvml.driverVersion) + "; " + std::to_string(gpus.nvml.deviceCount) + " device(s)";
        reg.set(make("nvml.loaded", MetricStatus::Ok, std::move(reason), now));
    } else {
        reg.set(make("nvml.loaded", gpus.nvml.status == MetricStatus::NotCollected ? MetricStatus::Unsupported : gpus.nvml.status, gpus.nvml.reason, now));
    }

    static constexpr const char* kNvmlIds[] = {"nvml.utilization", "nvml.memory", "nvml.clocks", "nvml.temperature", "nvml.power",
                                               "nvml.clock_event_reasons", "nvml.pcie_link", "nvml.pcie_throughput", "nvml.process_memory"};
    auto setAllNvml = [&](MetricStatus st, const std::string& why) {
        for (const char* id : kNvmlIds) reg.set(make(id, st, why, now));
    };
    if (!nvmlOk) {
        setAllNvml(gpus.nvml.status == MetricStatus::NotCollected ? MetricStatus::Unsupported : gpus.nvml.status, "NVML is not available: " + gpus.nvml.reason);
    } else if (!nvidia || !nvidia->nvmlIndex) {
        const std::string why = !nvidia ? "there is no NVIDIA adapter to probe" : "the NVIDIA adapter could not be tied to an NVML device (" + nvidia->mappingNote + ")";
        setAllNvml(!nvidia ? MetricStatus::Unsupported : MetricStatus::Ambiguous, why);
    } else {
        const unsigned index = *nvidia->nvmlIndex;
        auto sample = p.nvml->sample(index);
        if (!sample) {
            setAllNvml(MetricStatus::Invalid, "NVML sampling failed: " + sample.error().userMessage);
        } else {
            const NvmlSample& s = sample.value();
            reg.set(combineMetricStatuses("nvml.utilization", s, {GpuMetric::UtilPercent, GpuMetric::MemUtilPercent}, now));
            reg.set(combineMetricStatuses("nvml.memory", s, {GpuMetric::MemUsedBytes, GpuMetric::MemTotalBytes}, now));
            reg.set(combineMetricStatuses("nvml.clocks", s, {GpuMetric::ClockGraphicsMhz, GpuMetric::ClockMemoryMhz, GpuMetric::ClockSmMhz}, now));
            reg.set(combineMetricStatuses("nvml.temperature", s, {GpuMetric::TemperatureC}, now));
            reg.set(combineMetricStatuses("nvml.power", s, {GpuMetric::PowerMw}, now));
            reg.set(combineMetricStatuses("nvml.clock_event_reasons", s, {GpuMetric::ClockEventReasons}, now));
            reg.set(combineMetricStatuses("nvml.pcie_link", s, {GpuMetric::PcieGenerationCurrent, GpuMetric::PcieWidthCurrent}, now));
            reg.set(combineMetricStatuses("nvml.pcie_throughput", s, {GpuMetric::PcieTxKbPerS, GpuMetric::PcieRxKbPerS}, now));
            const Measured<bool> proc = p.nvml->probeProcessMemory(index);
            reg.set(make("nvml.process_memory", proc.status, proc.hasValue() ? "NVML reports per-process GPU memory on the probed device" : proc.reason, now));
        }
    }

    // ---- PDH ---------------------------------------------------------------------------------------------------------
    struct PdhItem {
        const char* id;
        const char* object;
        const char* counter;
    };
    static constexpr PdhItem kPdh[] = {{"pdh.gpu_engine", "GPU Engine", "Utilization Percentage"},
                                       {"pdh.gpu_process_memory", "GPU Process Memory", "Dedicated Usage"},
                                       {"pdh.physical_disk", "PhysicalDisk", "Disk Read Bytes/sec"}};
    for (const auto& item : kPdh) {
        const ProbeOutcome o = p.environment->probePdhCounter(item.object, item.counter);
        reg.set(make(item.id, o.status, o.reason, now));
    }

    // ---- Firmware / storage ------------------------------------------------------------------------------------------
    {
        auto raw = p.smbios->readRawTable();
        if (!raw) {
            reg.set(make("smbios.memory_devices", raw.error().code == ErrorCode::Denied ? MetricStatus::Denied : MetricStatus::Unsupported, raw.error().userMessage, now));
        } else if (auto parsed = parseSmbiosRawFirmwareTable(raw.value()); !parsed) {
            reg.set(make("smbios.memory_devices", MetricStatus::Invalid, parsed.error().userMessage, now));
        } else {
            int populated = 0;
            for (const auto& d : parsed.value().devices) populated += d.populated ? 1 : 0;
            if (populated > 0) reg.set(make("smbios.memory_devices", MetricStatus::Ok, std::to_string(populated) + " populated memory module record(s) parsed from SMBIOS", now));
            else reg.set(make("smbios.memory_devices", MetricStatus::NotCollected, "SMBIOS is present but lists no populated memory modules", now));
        }
    }
    {
        auto storage = p.storage->describePath(req.storagePath);
        if (!storage) {
            reg.set(make("storage.link_info", MetricStatus::Invalid, "storage mapping failed: " + storage.error().userMessage, now));
        } else if (storage.value().linkNegotiated.hasValue() && storage.value().linkMaximum.hasValue()) {
            reg.set(make("storage.link_info", MetricStatus::Ok, "negotiated and maximum PCIe link read for the drive behind " + storage.value().volume, now));
        } else {
            const auto& neg = storage.value().linkNegotiated;
            reg.set(make("storage.link_info", neg.status == MetricStatus::Ok ? MetricStatus::NotCollected : neg.status,
                         storage.value().mappingStatus == MetricStatus::Ambiguous ? storage.value().mappingNote : neg.reason, now));
        }
    }

    // ---- ETW / frames --------------------------------------------------------------------------------------------------
    auto token = p.environment->tokenFacts();
    MetricStatus rightsStatus = MetricStatus::Invalid;
    std::string rightsReason;
    if (!token) {
        rightsReason = "the process token could not be read: " + token.error().userMessage;
        reg.set(make("etw.realtime_rights", MetricStatus::Invalid, rightsReason, now));
        reg.set(make("etw.detailed_kernel", MetricStatus::Invalid, rightsReason, now));
        reg.set(make("etw.cpu_sampling", MetricStatus::Invalid, rightsReason, now));
    } else {
        const TokenFacts& t = token.value();
        if (t.elevated) {
            rightsStatus = MetricStatus::Ok;
            rightsReason = "the process is elevated, which allows real-time event traces";
        } else if (t.performanceLogUsersMember) {
            rightsStatus = MetricStatus::Ok;
            rightsReason = "the token includes the Performance Log Users group, which allows real-time event traces";
        } else {
            rightsStatus = MetricStatus::Denied;
            rightsReason = "the process is not elevated and its token does not include the Performance Log Users group";
        }
        reg.set(make("etw.realtime_rights", rightsStatus, rightsReason, now));
        reg.set(make("etw.detailed_kernel", t.elevated ? MetricStatus::Ok : MetricStatus::Denied,
                     t.elevated ? "the process is elevated, so the kernel logger can be started" : "the kernel logger can be started only by an elevated process; this process is not elevated", now));
        reg.set(make("etw.cpu_sampling", t.systemProfilePrivilegePresent ? MetricStatus::Ok : MetricStatus::Denied,
                     t.systemProfilePrivilegePresent ? "SeSystemProfilePrivilege is present in the process token" : "SeSystemProfilePrivilege is not present in the process token", now));
    }

    {
        const ProbeOutcome pm = p.environment->probePresentMonBinary();
        MetricStatus st = pm.status;
        std::string reason = pm.reason;
        if (pm.status == MetricStatus::Ok) {
            if (rightsStatus == MetricStatus::Ok) {
                reason += "; tracing rights: " + rightsReason;
            } else {
                st = rightsStatus == MetricStatus::Denied ? MetricStatus::Denied : MetricStatus::Invalid;
                reason += "; capture is not possible from this process: " + rightsReason;
            }
        } else {
            reason += "; tracing rights: " + rightsReason;
        }
        reg.set(make("frames.presentmon", st, std::move(reason), now));
    }

    // ---- Deep analysis -------------------------------------------------------------------------------------------------
    {
        const ProbeOutcome g = p.environment->probeGhidra();
        reg.set(make("deep.ghidra", g.status, g.reason, now));
    }

    // Keep the registry in catalog order so output is stable.
    CapabilityRegistry ordered;
    for (const auto& t : capabilityCatalog()) {
        if (const Capability* c = reg.find(t.id)) ordered.set(*c);
    }
    return ordered;
}

}  // namespace ludoris::inventory
