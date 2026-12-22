#include "adapter_mapping.h"

#include <algorithm>

namespace ludoris::inventory {

std::string adapterKeyFor(const DxgiAdapterInfo& a) {
    if (a.pci) return pciAdapterKey(*a.pci);
    return "luid:" + a.luid;
}

const GpuInfo* findAdapterByKey(const std::vector<GpuInfo>& gpus, std::string_view key) {
    for (const auto& g : gpus)
        if (g.adapterKey == key) return &g;
    return nullptr;
}

std::vector<AdapterMapping> mapAdaptersToNvml(const std::vector<DxgiAdapterInfo>& adapters, const NvmlRuntimeInfo& runtime,
                                              const std::vector<NvmlDeviceInfo>& devices) {
    std::vector<AdapterMapping> out(adapters.size());

    auto sameVendorDevice = [](const DxgiAdapterInfo& a, const NvmlDeviceInfo& d) {
        return d.pciIdsKnown && d.pciVendorId == a.vendorId && d.pciDeviceId == a.deviceId;
    };

    for (size_t i = 0; i < adapters.size(); ++i) {
        const DxgiAdapterInfo& a = adapters[i];
        AdapterMapping& m = out[i];
        if (a.vendorId != kVendorNvidia) {
            m.quality = AdapterMappingQuality::NotNvidia;
            m.note = "vendor id is not NVIDIA (0x10DE), so NVML does not cover this adapter";
            continue;
        }
        if (runtime.status != MetricStatus::Ok) {
            m.quality = AdapterMappingQuality::NvmlUnavailable;
            m.note = "NVML is not available: " + runtime.reason;
            continue;
        }

        // 1. Exact PCI address.
        if (a.pci) {
            std::vector<const NvmlDeviceInfo*> hits;
            for (const auto& d : devices)
                if (d.pci && *d.pci == *a.pci) hits.push_back(&d);
            if (hits.size() == 1) {
                m.quality = AdapterMappingQuality::ExactPci;
                m.nvmlIndex = hits[0]->index;
                m.note = "DXGI/D3DKMT PCI address " + pciLocationString(*a.pci) + " equals the NVML bus id " + pciBusIdString(*hits[0]->pci);
                continue;
            }
        }

        // 2. Vendor+device uniqueness: exactly one such adapter and exactly one such NVML device.
        const auto adapterPeers = std::count_if(adapters.begin(), adapters.end(), [&](const DxgiAdapterInfo& o) {
            return o.vendorId == a.vendorId && o.deviceId == a.deviceId;
        });
        std::vector<const NvmlDeviceInfo*> peers;
        for (const auto& d : devices)
            if (sameVendorDevice(a, d)) peers.push_back(&d);

        if (peers.empty()) {
            m.quality = AdapterMappingQuality::NvmlUnavailable;
            m.note = "NVML is loaded but lists no device with PCI id " + std::to_string(a.vendorId) + ":" + std::to_string(a.deviceId) +
                     " (the GPU may be in a mode NVML cannot query)";
            continue;
        }
        if (adapterPeers == 1 && peers.size() == 1) {
            m.quality = AdapterMappingQuality::VendorDeviceUnique;
            m.nvmlIndex = peers[0]->index;
            m.note = a.pci ? "PCI addresses did not match; the vendor/device pair is unique on both sides"
                           : "no PCI address from D3DKMT; the vendor/device pair is unique on both sides";
            continue;
        }
        m.quality = AdapterMappingQuality::Ambiguous;
        m.note = std::to_string(adapterPeers) + " DXGI adapter(s) and " + std::to_string(peers.size()) +
                 " NVML device(s) share this vendor/device id and the PCI addresses do not prove which is which; no mapping is claimed";
    }

    // A device claimed twice cannot be trusted for either adapter.
    for (size_t i = 0; i < out.size(); ++i) {
        if (!out[i].nvmlIndex) continue;
        for (size_t j = i + 1; j < out.size(); ++j) {
            if (out[j].nvmlIndex && *out[j].nvmlIndex == *out[i].nvmlIndex) {
                for (size_t k : {i, j}) {
                    out[k].quality = AdapterMappingQuality::Ambiguous;
                    out[k].nvmlIndex.reset();
                    out[k].note = "two adapters resolved to the same NVML device; no mapping is claimed";
                }
            }
        }
    }
    return out;
}

}  // namespace ludoris::inventory
