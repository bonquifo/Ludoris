#include "cpu_probe.h"

#include "cpu_arch_table.h"
#include "text_util.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <vector>

namespace ludoris::inventory {

namespace {

SourceRef src(const std::string& what) { return SourceRef{what, "", "system"}; }

std::string kibText(std::int64_t bytes) {
    if (bytes >= 1024 * 1024 && bytes % (1024 * 1024) == 0) return std::to_string(bytes / (1024 * 1024)) + " MiB";
    return std::to_string(bytes / 1024) + " KiB";
}

struct CacheStats {
    // size -> number of cache instances of that size at this level (data or unified caches only)
    std::map<std::int64_t, int> bySize;
};

struct Topology {
    int packages = 0;
    int cores = 0;
    int logical = 0;
    int groups = 0;
    CacheStats l1d, l2, l3;
};

Result<Topology> readTopology() {
    DWORD length = 0;
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &length);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || length == 0)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "CPU topology is unavailable.",
                         "GetLogicalProcessorInformationEx size query failed: " + std::to_string(GetLastError()));
    std::vector<unsigned char> buffer(length);
    if (!GetLogicalProcessorInformationEx(RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &length))
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "CPU topology is unavailable.",
                         "GetLogicalProcessorInformationEx failed: " + std::to_string(GetLastError()));

    Topology t;
    size_t offset = 0;
    while (offset + sizeof(DWORD) * 2 <= length) {
        const auto* rec = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + offset);
        if (rec->Size == 0 || offset + rec->Size > length) break;
        switch (rec->Relationship) {
            case RelationProcessorPackage:
                ++t.packages;
                break;
            case RelationProcessorCore: {
                ++t.cores;
                const auto& p = rec->Processor;
                for (WORD g = 0; g < p.GroupCount; ++g) t.logical += std::popcount(static_cast<std::uint64_t>(p.GroupMask[g].Mask));
                break;
            }
            case RelationGroup:
                t.groups = rec->Group.ActiveGroupCount;
                break;
            case RelationCache: {
                const auto& c = rec->Cache;
                if (c.Type != CacheData && c.Type != CacheUnified) break;
                CacheStats* stats = c.Level == 1 ? &t.l1d : c.Level == 2 ? &t.l2 : c.Level == 3 ? &t.l3 : nullptr;
                if (stats) ++stats->bySize[static_cast<std::int64_t>(c.CacheSize)];
                break;
            }
            default:
                break;
        }
        offset += rec->Size;
    }
    return t;
}

// One cache level -> Measured. Uniform size: that size (per instance) with the instance count in the reason.
// Mixed sizes (hybrid CPUs): Ambiguous, with the breakdown in the reason; no single number is invented.
Measured<std::int64_t> cacheMeasured(const CacheStats& s, const char* level) {
    const auto source = src("win32.GetLogicalProcessorInformationEx");
    if (s.bySize.empty())
        return Measured<std::int64_t>::missing(MetricStatus::Unsupported, std::string(level) + " cache not reported by the OS", source);
    if (s.bySize.size() == 1) {
        const auto [size, count] = *s.bySize.begin();
        auto m = Measured<std::int64_t>::ok(size, source);
        m.reason = "per instance; " + std::to_string(count) + " instance(s), " + kibText(size * count) + " total";
        return m;
    }
    std::string breakdown;
    for (const auto& [size, count] : s.bySize) breakdown += (breakdown.empty() ? "" : ", ") + std::to_string(count) + " x " + kibText(size);
    return Measured<std::int64_t>::missing(MetricStatus::Ambiguous, std::string(level) + " cache sizes differ between cores: " + breakdown, source);
}

struct CpuidIdentity {
    std::string vendor;
    std::string brand;
    int family = 0;
    int model = 0;
    int stepping = 0;
};

CpuidIdentity readCpuid() {
    CpuidIdentity id;
    int regs[4]{};
    __cpuid(regs, 0);
    const int maxLeaf = regs[0];
    char vendor[13]{};
    std::memcpy(vendor + 0, &regs[1], 4);  // EBX
    std::memcpy(vendor + 4, &regs[3], 4);  // EDX
    std::memcpy(vendor + 8, &regs[2], 4);  // ECX
    id.vendor = vendor;

    if (maxLeaf >= 1) {
        __cpuid(regs, 1);
        const unsigned eax = static_cast<unsigned>(regs[0]);
        const int baseFamily = (eax >> 8) & 0xF;
        const int baseModel = (eax >> 4) & 0xF;
        const int extModel = (eax >> 16) & 0xF;
        const int extFamily = (eax >> 20) & 0xFF;
        id.stepping = static_cast<int>(eax & 0xF);
        id.family = baseFamily == 0xF ? baseFamily + extFamily : baseFamily;
        id.model = (baseFamily == 0x6 || baseFamily == 0xF) ? (extModel << 4) | baseModel : baseModel;
    }
    __cpuid(regs, static_cast<int>(0x80000000));
    if (static_cast<unsigned>(regs[0]) >= 0x80000004u) {
        char brand[49]{};
        for (int i = 0; i < 3; ++i) {
            __cpuid(regs, static_cast<int>(0x80000002u + static_cast<unsigned>(i)));
            std::memcpy(brand + i * 16, regs, 16);
        }
        id.brand = trimAscii(brand);
    }
    return id;
}

Measured<double> readNominalMhz() {
    const wchar_t* key = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0";
    DWORD mhz = 0;
    DWORD size = sizeof(mhz);
    const LSTATUS rc = RegGetValueW(HKEY_LOCAL_MACHINE, key, L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &size);
    const SourceRef source{"registry:HKLM\\HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0\\~MHz", "", "device"};
    if (rc != ERROR_SUCCESS || mhz == 0)
        return Measured<double>::missing(rc == ERROR_ACCESS_DENIED ? MetricStatus::Denied : MetricStatus::Unsupported,
                                         "registry ~MHz not readable (error " + std::to_string(rc) + ")", source);
    auto m = Measured<double>::ok(static_cast<double>(mhz), source);
    m.reason = "reported nominal (registry ~MHz of processor 0), not a measured clock";
    return m;
}

}  // namespace

Result<CpuInfo> CpuProbe::query() {
    LUDORIS_TRY(topology, readTopology());
    const Topology& t = topology.value();
    const CpuidIdentity id = readCpuid();

    CpuInfo cpu;
    cpu.brand = id.brand;
    cpu.vendor = id.vendor;
    cpu.family = id.family;
    cpu.model = id.model;
    cpu.stepping = id.stepping;
    cpu.packages = t.packages;
    cpu.physicalCores = t.cores;
    cpu.logicalProcessors = t.logical;
    cpu.processorGroups = t.groups;
    cpu.l1dBytes = cacheMeasured(t.l1d, "L1d");
    cpu.l2Bytes = cacheMeasured(t.l2, "L2");
    cpu.l3Bytes = cacheMeasured(t.l3, "L3");
    cpu.nominalMhz = readNominalMhz();

    const SourceRef archSource{std::string(kCpuArchTableVersion), "", "device"};
    if (auto arch = lookupMicroarchitecture(id.vendor, id.family, id.model)) {
        cpu.microarchitecture = Measured<std::string>::ok(*arch, archSource);
    } else {
        cpu.microarchitecture = Measured<std::string>::missing(
            MetricStatus::Unsupported,
            "family " + std::to_string(id.family) + " model " + std::to_string(id.model) + " is not listed in " + std::string(kCpuArchTableVersion),
            archSource);
    }
    return cpu;
}

}  // namespace ludoris::inventory
