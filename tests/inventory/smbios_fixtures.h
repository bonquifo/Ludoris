#pragma once
// Hand-built SMBIOS tables for parser tests.
#include <cstdint>
#include <string>
#include <vector>

namespace ludoris::inventory::testing {

struct Type17Spec {
    std::uint16_t handle = 0x1100;
    std::uint16_t arrayHandle = 0x1000;
    std::uint16_t sizeField = 0x4000;         // MiB unless bit 15 set
    std::uint32_t extendedSizeMiB = 0;        // used when sizeField == 0x7FFF
    std::uint8_t formFactor = 0x09;           // DIMM
    std::uint8_t memoryType = 0x22;           // DDR5
    std::uint16_t speed = 5600;
    std::uint16_t configuredSpeed = 5600;
    std::uint32_t extendedSpeed = 0;
    std::uint32_t extendedConfiguredSpeed = 0;
    std::string locator = "DIMM_A1";
    std::string bankLocator = "BANK 0";
    std::string manufacturer = "Contoso Memory";
    std::string serial = "SN-SECRET-0042";
    std::string assetTag = "ASSET-TAG-7";
    std::string partNumber = "CM5U16G56";
    std::uint8_t length = 0x5C;               // SMBIOS 3.7 layout
    bool omitStringTable = false;             // structure ends with no string-set terminator
    std::uint8_t locatorIndexOverride = 0;    // 0: use the real index
    std::uint8_t memoryTypeRaw = 0;           // unused
};

inline void put16(std::vector<std::uint8_t>& v, size_t off, std::uint16_t x) {
    v[off] = static_cast<std::uint8_t>(x & 0xFF);
    v[off + 1] = static_cast<std::uint8_t>(x >> 8);
}
inline void put32(std::vector<std::uint8_t>& v, size_t off, std::uint32_t x) {
    for (int i = 0; i < 4; ++i) v[off + static_cast<size_t>(i)] = static_cast<std::uint8_t>((x >> (8 * i)) & 0xFF);
}

inline void appendStrings(std::vector<std::uint8_t>& out, const std::vector<std::string>& strings) {
    if (strings.empty()) {
        out.push_back(0);
        out.push_back(0);
        return;
    }
    for (const auto& s : strings) {
        out.insert(out.end(), s.begin(), s.end());
        out.push_back(0);
    }
    out.push_back(0);
}

inline std::vector<std::uint8_t> type17(const Type17Spec& s) {
    std::vector<std::uint8_t> f(s.length, 0);
    f[0] = 17;
    f[1] = s.length;
    put16(f, 2, s.handle);
    if (s.length >= 0x06) put16(f, 4, s.arrayHandle);
    if (s.length >= 0x0E) {
        put16(f, 0x08, 64);
        put16(f, 0x0A, 64);
        put16(f, 0x0C, s.sizeField);
    }
    if (s.length >= 0x0F) f[0x0E] = s.formFactor;
    std::vector<std::string> strings;
    auto idx = [&](const std::string& str) -> std::uint8_t {
        if (str.empty()) return 0;
        strings.push_back(str);
        return static_cast<std::uint8_t>(strings.size());
    };
    if (s.length >= 0x12) {
        f[0x10] = idx(s.locator);
        if (s.locatorIndexOverride) f[0x10] = s.locatorIndexOverride;
        f[0x11] = idx(s.bankLocator);
    }
    if (s.length >= 0x13) f[0x12] = s.memoryType;
    if (s.length >= 0x17) put16(f, 0x15, s.speed);
    if (s.length >= 0x1B) {
        f[0x17] = idx(s.manufacturer);
        f[0x18] = idx(s.serial);
        f[0x19] = idx(s.assetTag);
        f[0x1A] = idx(s.partNumber);
    }
    if (s.length >= 0x20) put32(f, 0x1C, s.extendedSizeMiB);
    if (s.length >= 0x22) put16(f, 0x20, s.configuredSpeed);
    if (s.length >= 0x58) put32(f, 0x54, s.extendedSpeed);
    if (s.length >= 0x5C) put32(f, 0x58, s.extendedConfiguredSpeed);
    std::vector<std::uint8_t> out = f;
    if (!s.omitStringTable) appendStrings(out, strings);
    return out;
}

inline std::vector<std::uint8_t> type16(std::uint16_t handle = 0x1000, std::uint8_t ecc = 0x03, std::uint32_t maxKb = 0x00400000, std::uint16_t slots = 4) {
    std::vector<std::uint8_t> f(0x17, 0);
    f[0] = 16;
    f[1] = 0x17;
    put16(f, 2, handle);
    f[4] = 0x03;  // system board
    f[5] = 0x03;  // system memory
    f[6] = ecc;
    put32(f, 7, maxKb);
    put16(f, 0x0D, slots);
    std::vector<std::uint8_t> out = f;
    appendStrings(out, {});
    return out;
}

inline std::vector<std::uint8_t> endOfTable() {
    std::vector<std::uint8_t> f = {127, 4, 0xFF, 0xFE};
    appendStrings(f, {});
    return f;
}

inline std::vector<std::uint8_t> concat(std::initializer_list<std::vector<std::uint8_t>> parts) {
    std::vector<std::uint8_t> out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

// RawSMBIOSData wrapper as GetSystemFirmwareTable('RSMB') returns it.
inline std::vector<std::uint8_t> rawWrap(const std::vector<std::uint8_t>& table, int major = 3, int minor = 7) {
    std::vector<std::uint8_t> out(8, 0);
    out[0] = 0;
    out[1] = static_cast<std::uint8_t>(major);
    out[2] = static_cast<std::uint8_t>(minor);
    put32(out, 4, static_cast<std::uint32_t>(table.size()));
    out.insert(out.end(), table.begin(), table.end());
    return out;
}

}  // namespace ludoris::inventory::testing
