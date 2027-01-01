#include "gpu_collector.h"

#include "adapter_mapping.h"

#include <map>

namespace ludoris::inventory {

namespace {

Measured<std::string> pcieText(const Measured<int>& gen, const Measured<int>& width) {
    if (gen.hasValue() && width.hasValue())
        return Measured<std::string>::ok("Gen" + std::to_string(*gen.value) + " x" + std::to_string(*width.value), SourceRef{"nvml", "", "device"});
    const Measured<int>& bad = gen.hasValue() ? width : gen;
    return Measured<std::string>::missing(bad.status, bad.reason, bad.source);
}

GpuInfo buildGpu(const DxgiAdapterInfo& a, const AdapterMapping& m, const NvmlRuntimeInfo& runtime, const NvmlDeviceInfo* device,
                 const std::optional<std::string>& selectedKey) {
    GpuInfo g;
    g.adapterKey = adapterKeyFor(a);
    g.luid = a.luid;
    g.name = a.name;
    g.vendorId = a.vendorId;
    g.deviceId = a.deviceId;
    g.subsystemId = a.subsystemId;
    g.revision = a.revision;
    g.isNvidia = a.vendorId == kVendorNvidia;
    g.isSoftware = false;
    g.dedicatedVramBytes = a.dedicatedVramBytes;
    g.pciLocation = a.pciLocation;
    g.mappingQuality = m.quality;
    g.mappingNote = m.note;
    g.nvmlIndex = m.nvmlIndex;
    g.selectedForCapture = selectedKey && *selectedKey == g.adapterKey;
    g.integrated = a.integrated;

    // Driver version: the NVIDIA driver release number (what nvidia-smi shows) when NVML is mapped, the DXGI
    // user-mode driver version otherwise.
    if (device && runtime.status == MetricStatus::Ok && !runtime.driverVersion.empty())
        g.driverVersion = Measured<std::string>::ok(runtime.driverVersion, SourceRef{"nvml", runtime.nvmlVersion, "system"});
    else
        g.driverVersion = a.umdDriverVersion;

    if (device) {
        g.pcieCurrent = pcieText(device->pcieGenerationCurrent, device->pcieWidthCurrent);
        g.pcieMaximum = pcieText(device->pcieGenerationMax, device->pcieWidthMax);
        if (device->uuid.hasValue()) g.nvmlUuid = *device->uuid.value;
        if (!g.dedicatedVramBytes.hasValue() && device->totalMemoryBytes.hasValue()) g.dedicatedVramBytes = device->totalMemoryBytes;
        g.powerLimitWatts = device->powerLimitMilliwatts.hasValue()
                                ? Measured<double>::ok(static_cast<double>(*device->powerLimitMilliwatts.value) / 1000.0, device->powerLimitMilliwatts.source)
                                : Measured<double>::missing(device->powerLimitMilliwatts.status, device->powerLimitMilliwatts.reason, device->powerLimitMilliwatts.source);
        g.fanCount = device->fanCount;
        g.defaultPowerLimitWatts =
            device->defaultPowerLimitMilliwatts.hasValue()
                ? Measured<double>::ok(static_cast<double>(*device->defaultPowerLimitMilliwatts.value) / 1000.0, device->defaultPowerLimitMilliwatts.source)
                : Measured<double>::missing(device->defaultPowerLimitMilliwatts.status, device->defaultPowerLimitMilliwatts.reason,
                                            device->defaultPowerLimitMilliwatts.source);
        g.bar1Bytes = device->bar1TotalBytes;
    } else {
        MetricStatus st = MetricStatus::Unsupported;
        std::string why;
        switch (m.quality) {
            case AdapterMappingQuality::NotNvidia:
                why = "PCIe link readings come from NVML, which covers NVIDIA adapters only";
                break;
            case AdapterMappingQuality::Ambiguous:
                st = MetricStatus::Ambiguous;
                why = "the adapter could not be tied to exactly one NVML device";
                break;
            case AdapterMappingQuality::NvmlUnavailable:
                st = runtime.status == MetricStatus::Ok ? MetricStatus::NotCollected : runtime.status;
                why = "NVML is not available for this adapter: " + (runtime.status == MetricStatus::Ok ? m.note : runtime.reason);
                break;
            default:
                why = "no NVML device";
                break;
        }
        g.pcieCurrent = Measured<std::string>::missing(st, why, SourceRef{"nvml", "", "device"});
        g.powerLimitWatts = Measured<double>::missing(st, why, SourceRef{"nvml", "", "device"});
        g.fanCount = Measured<int>::missing(st, why, SourceRef{"nvml", "", "device"});
        g.defaultPowerLimitWatts = Measured<double>::missing(st, why, SourceRef{"nvml", "", "device"});
        g.bar1Bytes = Measured<std::int64_t>::missing(st, why, SourceRef{"nvml", "", "device"});
        g.pcieMaximum = Measured<std::string>::missing(st, why, SourceRef{"nvml", "", "device"});
    }
    return g;
}

}  // namespace

GpuCollection collectGpus(const HardwareProviders& p, const std::optional<std::string>& selectedKey) {
    GpuCollection c;
    c.nvml = p.nvml->runtime();
    if (c.nvml.status == MetricStatus::Ok) c.nvmlDevices = p.nvml->devices();

    auto enumerated = p.dxgi->enumerate();
    if (!enumerated) {
        c.dxgiProblem = enumerated.error().userMessage + (enumerated.error().technicalDetail.empty() ? "" : " (" + enumerated.error().technicalDetail + ")");
        return c;
    }
    c.dxgiAvailable = true;

    std::vector<DxgiAdapterInfo> hardware;
    for (auto& a : enumerated.value()) {
        if (a.isSoftware()) {
            ++c.excludedSoftwareAdapters;
            continue;
        }
        hardware.push_back(std::move(a));
    }
    const auto mappings = mapAdaptersToNvml(hardware, c.nvml, c.nvmlDevices);

    std::map<unsigned, const NvmlDeviceInfo*> byIndex;
    for (const auto& d : c.nvmlDevices) byIndex[d.index] = &d;

    for (size_t i = 0; i < hardware.size(); ++i) {
        const NvmlDeviceInfo* device = nullptr;
        if (mappings[i].nvmlIndex) {
            if (auto it = byIndex.find(*mappings[i].nvmlIndex); it != byIndex.end()) device = it->second;
        }
        c.gpus.push_back(buildGpu(hardware[i], mappings[i], c.nvml, device, selectedKey));
        if (hardware[i].umdDriverVersion.hasValue()) c.umdVersions[c.gpus.back().adapterKey] = *hardware[i].umdDriverVersion.value;
        if (hardware[i].hags.hasValue()) c.hagsStates[c.gpus.back().adapterKey] = *hardware[i].hags.value;
    }
    return c;
}

}  // namespace ludoris::inventory
