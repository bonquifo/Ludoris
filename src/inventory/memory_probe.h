#pragma once
#include "providers.h"
#include "smbios_parser.h"

namespace ludoris::inventory {

// GlobalMemoryStatusEx + GetPhysicallyInstalledSystemMemory + GetPerformanceInfo.
class SystemMemoryCounters final : public IMemoryCounters {
public:
    Result<MemoryCounters> query() override;
};

// GetSystemFirmwareTable('RSMB', 0, ...). Read-only firmware table access.
class SystemSmbiosSource final : public ISmbiosSource {
public:
    Result<std::vector<std::uint8_t>> readRawTable() override;
};

// Assembles MemoryInfo from counters and an SMBIOS read. Pure: all inputs are values.
// `smbiosNote` receives a one-line description of the SMBIOS result for the snapshot's freshness note.
// The mainboard and every memory slot, empty ones included, from the same SMBIOS table.
PlatformInfo buildPlatformInfo(const Result<std::vector<std::uint8_t>>& smbiosRaw);
MemoryInfo buildMemoryInfo(const Result<MemoryCounters>& counters, const Result<std::vector<std::uint8_t>>& smbiosRaw,
                           std::string& smbiosNote);

}  // namespace ludoris::inventory
