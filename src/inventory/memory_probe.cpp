#include "memory_probe.h"

#include <windows.h>
#include <psapi.h>

#pragma comment(lib, "psapi.lib")

namespace ludoris::inventory {

Result<MemoryCounters> SystemMemoryCounters::query() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status))
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "Memory counters are unavailable.",
                         "GlobalMemoryStatusEx failed: " + std::to_string(GetLastError()));
    MemoryCounters c;
    c.totalPhysical = ByteCount{static_cast<std::int64_t>(status.ullTotalPhys)};
    c.availablePhysical = ByteCount{static_cast<std::int64_t>(status.ullAvailPhys)};

    PERFORMANCE_INFORMATION perf{};
    perf.cb = sizeof(perf);
    if (!GetPerformanceInfo(&perf, sizeof(perf)))
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "Commit counters are unavailable.",
                         "GetPerformanceInfo failed: " + std::to_string(GetLastError()));
    c.commitTotal = ByteCount{static_cast<std::int64_t>(perf.CommitTotal) * static_cast<std::int64_t>(perf.PageSize)};
    c.commitLimit = ByteCount{static_cast<std::int64_t>(perf.CommitLimit) * static_cast<std::int64_t>(perf.PageSize)};

    ULONGLONG installedKb = 0;
    const SourceRef source{"win32.GetPhysicallyInstalledSystemMemory", "", "system"};
    if (GetPhysicallyInstalledSystemMemory(&installedKb) && installedKb > 0) {
        c.installedPhysicalBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(installedKb) * 1024, source);
    } else {
        const DWORD err = GetLastError();
        c.installedPhysicalBytes = Measured<std::int64_t>::missing(err == ERROR_ACCESS_DENIED ? MetricStatus::Denied : MetricStatus::Unsupported,
                                                                   "GetPhysicallyInstalledSystemMemory failed: " + std::to_string(err), source);
    }
    return c;
}

Result<std::vector<std::uint8_t>> SystemSmbiosSource::readRawTable() {
    const DWORD size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (size == 0)
        return makeError(ErrorCode::Unsupported, Subsystem::Inventory, "This system does not expose SMBIOS memory information.",
                         "GetSystemFirmwareTable(RSMB) size query failed: " + std::to_string(GetLastError()));
    std::vector<std::uint8_t> buffer(size);
    const DWORD got = GetSystemFirmwareTable('RSMB', 0, buffer.data(), size);
    if (got == 0 || got > size)
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "The SMBIOS table could not be read.",
                         "GetSystemFirmwareTable(RSMB) failed: " + std::to_string(GetLastError()));
    buffer.resize(got);
    return buffer;
}

MemoryInfo buildMemoryInfo(const Result<MemoryCounters>& counters, const Result<std::vector<std::uint8_t>>& smbiosRaw,
                           std::string& smbiosNote) {
    MemoryInfo info;
    if (counters) {
        const auto& c = counters.value();
        info.totalPhysical = c.totalPhysical;
        info.availablePhysical = c.availablePhysical;
        info.commitTotal = c.commitTotal;
        info.commitLimit = c.commitLimit;
        info.installedPhysicalBytes = c.installedPhysicalBytes;
        info.countersStatus = MetricStatus::Ok;
        info.countersReason = "GlobalMemoryStatusEx and GetPerformanceInfo";
    } else {
        info.installedPhysicalBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, "memory counters failed: " + counters.error().userMessage);
        info.countersStatus = MetricStatus::Invalid;
        info.countersReason = counters.error().technicalDetail.empty() ? counters.error().userMessage : counters.error().technicalDetail;
    }

    // Channel mode can only be proven by firmware/chipset registers Ludoris does not read. Module count says nothing.
    info.channelMode = Measured<std::string>::missing(
        MetricStatus::NotCollected,
        "not verifiable from SMBIOS or Win32; it is never inferred from the number of installed modules",
        SourceRef{"smbios", "", "system"});

    if (!smbiosRaw) {
        smbiosNote = "SMBIOS unavailable: " + smbiosRaw.error().userMessage;
        return info;
    }
    auto parsed = parseSmbiosRawFirmwareTable(smbiosRaw.value());
    if (!parsed) {
        smbiosNote = "SMBIOS unparseable: " + parsed.error().userMessage;
        return info;
    }
    const SmbiosMemoryData& data = parsed.value();
    int populated = 0;
    for (const auto& d : data.devices) {
        if (!d.populated) continue;
        ++populated;
        MemoryModule m;
        m.locator = d.locator;
        m.bankLocator = d.bankLocator;
        m.sizeBytes = d.sizeBytes;
        m.speedMtPerS = d.speedMtPerS;
        m.configuredSpeedMtPerS = d.configuredSpeedMtPerS;
        m.type = d.type;
        m.manufacturer = d.manufacturer;
        m.partNumber = d.partNumber;
        info.modules.push_back(std::move(m));
    }
    smbiosNote = "SMBIOS " + std::to_string(data.versionMajor) + "." + std::to_string(data.versionMinor) + ": " + std::to_string(populated) +
                 " of " + std::to_string(data.devices.size()) + " memory slots populated";
    if (!data.warnings.empty()) smbiosNote += " (" + std::to_string(data.warnings.size()) + " parser warning(s): " + data.warnings.front() + ")";
    return info;
}

PlatformInfo buildPlatformInfo(const Result<std::vector<std::uint8_t>>& smbiosRaw) {
    PlatformInfo out;
    const auto unread = [&](const std::string& why) {
        out.boardManufacturer = Measured<std::string>::missing(MetricStatus::NotCollected, why, SourceRef{"smbios", "", "system"});
        out.boardProduct = out.boardManufacturer;
        return out;
    };
    if (!smbiosRaw) return unread("SMBIOS unavailable: " + smbiosRaw.error().userMessage);
    const auto parsed = parseSmbiosRawFirmwareTable(smbiosRaw.value());
    if (!parsed) return unread("SMBIOS unparseable: " + parsed.error().userMessage);
    out.boardManufacturer = parsed.value().boardManufacturer;
    out.boardProduct = parsed.value().boardProduct;
    for (const auto& d : parsed.value().devices) out.memorySlots.push_back({d.locator, d.populated, d.sizeBytes});
    return out;
}

}  // namespace ludoris::inventory
