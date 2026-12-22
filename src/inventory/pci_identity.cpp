#include "providers.h"

#include <cctype>
#include <cstdio>

namespace ludoris::inventory {

std::string pciAdapterKey(const PciAddress& a) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "pci:%04X:%02X:%02X.%X", a.domain, a.bus, a.device, a.function);
    return buf;
}

std::string pciLocationString(const PciAddress& a) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02X:%02X.%X", a.bus, a.device, a.function);
    return buf;
}

std::string pciBusIdString(const PciAddress& a) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%08X:%02X:%02X.%X", a.domain, a.bus, a.device, a.function);
    return buf;
}

namespace {
bool parseHex(std::string_view s, unsigned& out, unsigned maxDigits) {
    if (s.empty() || s.size() > maxDigits) return false;
    unsigned v = 0;
    for (char c : s) {
        unsigned d;
        if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}
}  // namespace

std::optional<PciAddress> parsePciBusId(std::string_view text) {
    // [domain:]bus:device.function with hex fields.
    PciAddress a;
    const auto dot = text.rfind('.');
    if (dot == std::string_view::npos) return std::nullopt;
    if (!parseHex(text.substr(dot + 1), a.function, 1) || a.function > 7) return std::nullopt;
    std::string_view head = text.substr(0, dot);
    const auto c2 = head.rfind(':');
    if (c2 == std::string_view::npos) return std::nullopt;
    if (!parseHex(head.substr(c2 + 1), a.device, 2) || a.device > 31) return std::nullopt;
    head = head.substr(0, c2);
    const auto c1 = head.rfind(':');
    if (c1 == std::string_view::npos) {
        if (!parseHex(head, a.bus, 2)) return std::nullopt;
    } else {
        if (!parseHex(head.substr(c1 + 1), a.bus, 2)) return std::nullopt;
        if (!parseHex(head.substr(0, c1), a.domain, 8)) return std::nullopt;
    }
    return a;
}

std::string_view gpuMetricId(GpuMetric m) {
    switch (m) {
        case GpuMetric::UtilPercent: return "gpu.util_percent";
        case GpuMetric::MemUtilPercent: return "gpu.mem_util_percent";
        case GpuMetric::MemUsedBytes: return "gpu.mem_used_bytes";
        case GpuMetric::MemTotalBytes: return "gpu.mem_total_bytes";
        case GpuMetric::TemperatureC: return "gpu.temperature_c";
        case GpuMetric::ClockGraphicsMhz: return "gpu.clock_graphics_mhz";
        case GpuMetric::ClockMemoryMhz: return "gpu.clock_memory_mhz";
        case GpuMetric::ClockSmMhz: return "gpu.clock_sm_mhz";
        case GpuMetric::PowerMw: return "gpu.power_mw";
        case GpuMetric::ClockEventReasons: return "gpu.clock_event_reasons";
        case GpuMetric::PcieGenerationCurrent: return "gpu.pcie_generation_current";
        case GpuMetric::PcieWidthCurrent: return "gpu.pcie_width_current";
        case GpuMetric::PcieTxKbPerS: return "gpu.pcie_tx_kb_per_s";
        case GpuMetric::PcieRxKbPerS: return "gpu.pcie_rx_kb_per_s";
        case GpuMetric::Count: break;
    }
    return {};
}

}  // namespace ludoris::inventory
