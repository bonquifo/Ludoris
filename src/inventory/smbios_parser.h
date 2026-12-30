#pragma once
// SMBIOS type 2 (mainboard maker and product only), type 3 (chassis type only), type 16 (Physical Memory Array) and type 17 (Memory Device) parser.
// Pure function over a byte buffer: no OS calls, so it is unit-testable with hand-built tables.
// Every read is bounds-checked. Serial numbers and asset tags are never read or stored.
#include "../domain/measured.h"
#include "../domain/result.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ludoris::inventory {

struct SmbiosMemoryArray {
    std::uint16_t handle = 0;
    Measured<std::int64_t> maxCapacityBytes;
    Measured<int> deviceSlots;                 // "number of memory devices" the array can hold
    Measured<std::string> errorCorrection;     // as the firmware reports it (e.g. "None", "Multi-bit ECC")
};

struct SmbiosMemoryDevice {
    std::uint16_t handle = 0;
    std::uint16_t arrayHandle = 0;
    bool populated = false;                    // false: empty slot (size field 0) or size unknown
    std::string locator;                       // device locator, e.g. "DIMM 1"
    std::string bankLocator;
    Measured<std::int64_t> sizeBytes;
    Measured<int> speedMtPerS;
    Measured<int> configuredSpeedMtPerS;
    Measured<std::string> type;                // DDR4 / DDR5 / ...
    Measured<std::string> formFactor;
    Measured<std::string> manufacturer;
    Measured<std::string> partNumber;
    Measured<int> dataWidthBits;
    Measured<int> totalWidthBits;
};

struct SmbiosMemoryData {
    int versionMajor = 0;
    int versionMinor = 0;
    std::vector<SmbiosMemoryArray> arrays;
    std::vector<SmbiosMemoryDevice> devices;
    std::optional<std::uint8_t> chassisType;   // type 3 offset 05h without the lock bit; first chassis structure
    Measured<std::string> boardManufacturer;   // type 2; its serial number and asset tag are never read
    Measured<std::string> boardProduct;
    // Problems found while walking the table (truncation, bad lengths, missing string terminators).
    // Structures that could not be fully bounds-checked are skipped, never partially trusted.
    std::vector<std::string> warnings;
    bool complete = true;                      // false when the walk stopped before the end-of-table structure
};

// Parses the buffer returned by GetSystemFirmwareTable('RSMB', 0, ...): an 8-byte RawSMBIOSData header
// followed by the structure table. Error: ParseError when even the header is unusable.
Result<SmbiosMemoryData> parseSmbiosRawFirmwareTable(std::span<const std::uint8_t> raw);

// Parses a bare structure table (no RawSMBIOSData header).
SmbiosMemoryData parseSmbiosStructureTable(std::span<const std::uint8_t> table, int versionMajor, int versionMinor);

// Name for the SMBIOS "memory type" code (offset 0x12 of type 17); empty when not in the table.
std::string smbiosMemoryTypeName(std::uint8_t code);

}  // namespace ludoris::inventory
