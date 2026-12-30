#include "smbios_parser.h"

#include <cstdio>
#include <limits>

namespace ludoris::inventory {

namespace {

constexpr const char* kSource = "smbios";
SourceRef src() { return SourceRef{kSource, "", "system"}; }

constexpr size_t kMaxStructures = 8192;  // sanity bound; real tables hold a few hundred

struct Reader {
    std::span<const std::uint8_t> bytes;  // the formatted area of ONE structure (already bounds-checked)
    bool has(size_t offset, size_t size) const { return offset <= bytes.size() && size <= bytes.size() - offset; }
    std::uint8_t u8(size_t o) const { return bytes[o]; }
    std::uint16_t u16(size_t o) const {
        return static_cast<std::uint16_t>(bytes[o] | (bytes[o + 1] << 8));
    }
    std::uint32_t u32(size_t o) const {
        return static_cast<std::uint32_t>(bytes[o]) | (static_cast<std::uint32_t>(bytes[o + 1]) << 8) |
               (static_cast<std::uint32_t>(bytes[o + 2]) << 16) | (static_cast<std::uint32_t>(bytes[o + 3]) << 24);
    }
    std::uint64_t u64(size_t o) const { return u32(o) | (static_cast<std::uint64_t>(u32(o + 4)) << 32); }
};

// The unformatted string-set that follows a structure: strings separated by NUL, terminated by an empty string.
struct StringSet {
    std::vector<std::string> strings;
};

std::string sanitize(std::span<const std::uint8_t> raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::uint8_t b : raw) out.push_back(b >= 0x20 && b <= 0x7E ? static_cast<char>(b) : '?');
    // trim trailing/leading spaces
    size_t b = 0, e = out.size();
    while (b < e && out[b] == ' ') ++b;
    while (e > b && out[e - 1] == ' ') --e;
    return out.substr(b, e - b);
}

// Finds the end of the string set starting at `start`. Returns false when no terminating double-NUL lies inside
// [start, end). On success `next` is the offset of the following structure and `set` holds the strings.
bool readStringSet(std::span<const std::uint8_t> table, size_t start, StringSet& set, size_t& next) {
    set.strings.clear();
    const size_t end = table.size();
    size_t pos = start;
    if (pos >= end) return false;
    // An empty string set is two NUL bytes.
    if (pos + 1 < end && table[pos] == 0 && table[pos + 1] == 0) {
        next = pos + 2;
        return true;
    }
    while (pos < end) {
        size_t strEnd = pos;
        while (strEnd < end && table[strEnd] != 0) ++strEnd;
        if (strEnd >= end) return false;  // unterminated string
        set.strings.push_back(sanitize(table.subspan(pos, strEnd - pos)));
        pos = strEnd + 1;
        if (pos >= end) return false;     // missing the final NUL
        if (table[pos] == 0) {
            next = pos + 1;
            return true;
        }
    }
    return false;
}

// String-table reference: 0 = none, 1..N = index. Anything else is reported as invalid, not guessed.
Measured<std::string> stringField(const Reader& r, size_t offset, const StringSet& set, const char* what) {
    if (!r.has(offset, 1)) return Measured<std::string>::missing(MetricStatus::Unsupported, std::string(what) + " field not present in this SMBIOS version", src());
    const std::uint8_t idx = r.u8(offset);
    if (idx == 0) return Measured<std::string>::missing(MetricStatus::NotCollected, std::string(what) + " not provided by firmware", src());
    if (idx > set.strings.size())
        return Measured<std::string>::missing(MetricStatus::Invalid, std::string(what) + " string index is outside the string table", src());
    const std::string& s = set.strings[idx - 1];
    if (s.empty()) return Measured<std::string>::missing(MetricStatus::NotCollected, std::string(what) + " is empty in firmware", src());
    return Measured<std::string>::ok(s, src());
}

std::string hex8(std::uint8_t v) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "0x%02X", v);
    return buf;
}

const char* formFactorName(std::uint8_t c) {
    switch (c) {
        case 0x01: return "Other";
        case 0x03: return "SIMM";
        case 0x04: return "SIP";
        case 0x05: return "Chip";
        case 0x06: return "DIP";
        case 0x07: return "ZIP";
        case 0x08: return "Proprietary Card";
        case 0x09: return "DIMM";
        case 0x0A: return "TSOP";
        case 0x0B: return "Row of chips";
        case 0x0C: return "RIMM";
        case 0x0D: return "SODIMM";
        case 0x0E: return "SRIMM";
        case 0x0F: return "FB-DIMM";
        case 0x10: return "Die";
        default: return nullptr;
    }
}

const char* eccName(std::uint8_t c) {
    switch (c) {
        case 0x01: return "Other";
        case 0x03: return "None";
        case 0x04: return "Parity";
        case 0x05: return "Single-bit ECC";
        case 0x06: return "Multi-bit ECC";
        case 0x07: return "CRC";
        default: return nullptr;
    }
}

void parseMemoryArray(const Reader& r, SmbiosMemoryData& out) {
    SmbiosMemoryArray a;
    a.handle = r.u16(2);
    if (r.has(0x07, 4)) {
        const std::uint32_t kb = r.u32(0x07);
        if (kb == 0x80000000u) {
            if (r.has(0x0F, 8)) {
                a.maxCapacityBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(r.u64(0x0F)), src());
            } else {
                a.maxCapacityBytes = Measured<std::int64_t>::missing(MetricStatus::Unsupported, "extended maximum capacity not present", src());
            }
        } else {
            a.maxCapacityBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(kb) * 1024, src());
        }
    } else {
        a.maxCapacityBytes = Measured<std::int64_t>::missing(MetricStatus::Unsupported, "maximum capacity field not present", src());
    }
    if (r.has(0x0D, 2)) a.deviceSlots = Measured<int>::ok(r.u16(0x0D), src());
    else a.deviceSlots = Measured<int>::missing(MetricStatus::Unsupported, "device count field not present", src());
    if (r.has(0x06, 1)) {
        if (const char* n = eccName(r.u8(0x06))) a.errorCorrection = Measured<std::string>::ok(n, src());
        else a.errorCorrection = Measured<std::string>::missing(MetricStatus::Unsupported, "unrecognized error-correction code " + hex8(r.u8(0x06)), src());
    } else {
        a.errorCorrection = Measured<std::string>::missing(MetricStatus::Unsupported, "error-correction field not present", src());
    }
    out.arrays.push_back(std::move(a));
}

Measured<int> speedField(const Reader& r, size_t offset, size_t extOffset, const char* what) {
    if (!r.has(offset, 2)) return Measured<int>::missing(MetricStatus::Unsupported, std::string(what) + " field not present in this SMBIOS version", src());
    std::uint32_t v = r.u16(offset);
    if (v == 0) return Measured<int>::missing(MetricStatus::NotCollected, std::string(what) + " reported as unknown (0) by firmware", src());
    if (v == 0xFFFF) {
        if (!r.has(extOffset, 4)) return Measured<int>::missing(MetricStatus::Invalid, std::string(what) + " says 'see extended field' but the extended field is not present", src());
        v = r.u32(extOffset) & 0x7FFFFFFFu;
        if (v == 0) return Measured<int>::missing(MetricStatus::NotCollected, std::string(what) + " extended value is 0 (unknown)", src());
    }
    if (v > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
        return Measured<int>::missing(MetricStatus::Invalid, std::string(what) + " out of range", src());
    return Measured<int>::ok(static_cast<int>(v), src());
}

void parseMemoryDevice(const Reader& r, const StringSet& set, SmbiosMemoryData& out) {
    SmbiosMemoryDevice d;
    d.handle = r.u16(2);
    if (r.has(4, 2)) d.arrayHandle = r.u16(4);

    // Size. 0 = no module installed; 0xFFFF = unknown; 0x7FFF = see extended size; bit 15 selects KiB units.
    if (r.has(0x0C, 2)) {
        const std::uint16_t raw = r.u16(0x0C);
        if (raw == 0) {
            d.sizeBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, "slot is empty (size 0)", src());
        } else if (raw == 0xFFFF) {
            d.sizeBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, "firmware reports the size as unknown", src());
        } else if (raw == 0x7FFF) {
            if (r.has(0x1C, 4)) {
                const std::uint32_t mib = r.u32(0x1C) & 0x7FFFFFFFu;
                if (mib == 0) {
                    d.sizeBytes = Measured<std::int64_t>::missing(MetricStatus::Invalid, "extended size is 0 although the size field points to it", src());
                } else {
                    d.sizeBytes = Measured<std::int64_t>::ok(static_cast<std::int64_t>(mib) * 1024 * 1024, src());
                    d.populated = true;
                }
            } else {
                d.sizeBytes = Measured<std::int64_t>::missing(MetricStatus::Invalid, "size says 'see extended size' but the structure is too short to hold it", src());
            }
        } else {
            const std::int64_t units = raw & 0x7FFF;
            const std::int64_t bytes = (raw & 0x8000) ? units * 1024 : units * 1024 * 1024;
            d.sizeBytes = Measured<std::int64_t>::ok(bytes, src());
            d.populated = true;
        }
    } else {
        d.sizeBytes = Measured<std::int64_t>::missing(MetricStatus::Unsupported, "size field not present", src());
    }

    auto loc = stringField(r, 0x10, set, "device locator");
    if (loc.hasValue()) d.locator = *loc.value;
    auto bank = stringField(r, 0x11, set, "bank locator");
    if (bank.hasValue()) d.bankLocator = *bank.value;

    if (r.has(0x0E, 1)) {
        if (const char* n = formFactorName(r.u8(0x0E))) d.formFactor = Measured<std::string>::ok(n, src());
        else d.formFactor = Measured<std::string>::missing(MetricStatus::Unsupported, "unrecognized form-factor code " + hex8(r.u8(0x0E)), src());
    } else {
        d.formFactor = Measured<std::string>::missing(MetricStatus::Unsupported, "form-factor field not present", src());
    }

    if (r.has(0x12, 1)) {
        const std::uint8_t code = r.u8(0x12);
        const std::string name = smbiosMemoryTypeName(code);
        if (code == 0x02) d.type = Measured<std::string>::missing(MetricStatus::NotCollected, "firmware reports the memory type as Unknown", src());
        else if (name.empty()) d.type = Measured<std::string>::missing(MetricStatus::Unsupported, "unrecognized SMBIOS memory type code " + hex8(code), src());
        else d.type = Measured<std::string>::ok(name, src());
    } else {
        d.type = Measured<std::string>::missing(MetricStatus::Unsupported, "memory type field not present", src());
    }

    auto width = [&](size_t off, const char* what) -> Measured<int> {
        if (!r.has(off, 2)) return Measured<int>::missing(MetricStatus::Unsupported, std::string(what) + " field not present", src());
        const std::uint16_t w = r.u16(off);
        if (w == 0 || w == 0xFFFF) return Measured<int>::missing(MetricStatus::NotCollected, std::string(what) + " unknown", src());
        return Measured<int>::ok(w, src());
    };
    d.totalWidthBits = width(0x08, "total width");
    d.dataWidthBits = width(0x0A, "data width");

    d.speedMtPerS = speedField(r, 0x15, 0x54, "speed");
    d.configuredSpeedMtPerS = speedField(r, 0x20, 0x58, "configured speed");
    d.manufacturer = stringField(r, 0x17, set, "manufacturer");
    // Offset 0x18 is the serial number and 0x19 the asset tag: deliberately never read.
    d.partNumber = stringField(r, 0x1A, set, "part number");

    out.devices.push_back(std::move(d));
}

}  // namespace

std::string smbiosMemoryTypeName(std::uint8_t code) {
    switch (code) {
        case 0x01: return "Other";
        case 0x03: return "DRAM";
        case 0x04: return "EDRAM";
        case 0x05: return "VRAM";
        case 0x06: return "SRAM";
        case 0x07: return "RAM";
        case 0x08: return "ROM";
        case 0x09: return "Flash";
        case 0x0A: return "EEPROM";
        case 0x0B: return "FEPROM";
        case 0x0C: return "EPROM";
        case 0x0D: return "CDRAM";
        case 0x0E: return "3DRAM";
        case 0x0F: return "SDRAM";
        case 0x10: return "SGRAM";
        case 0x11: return "RDRAM";
        case 0x12: return "DDR";
        case 0x13: return "DDR2";
        case 0x14: return "DDR2 FB-DIMM";
        case 0x18: return "DDR3";
        case 0x19: return "FBD2";
        case 0x1A: return "DDR4";
        case 0x1B: return "LPDDR";
        case 0x1C: return "LPDDR2";
        case 0x1D: return "LPDDR3";
        case 0x1E: return "LPDDR4";
        case 0x1F: return "Logical non-volatile device";
        case 0x20: return "HBM";
        case 0x21: return "HBM2";
        case 0x22: return "DDR5";
        case 0x23: return "LPDDR5";
        case 0x24: return "HBM3";
        default: return {};
    }
}

SmbiosMemoryData parseSmbiosStructureTable(std::span<const std::uint8_t> table, int versionMajor, int versionMinor) {
    SmbiosMemoryData out;
    out.versionMajor = versionMajor;
    out.versionMinor = versionMinor;

    size_t off = 0;
    bool sawEnd = false;
    size_t count = 0;
    while (off < table.size()) {
        if (++count > kMaxStructures) {
            out.warnings.push_back("structure count limit reached; table walk stopped");
            break;
        }
        // Common header: type(1) length(1) handle(2).
        if (table.size() - off < 4) {
            out.warnings.push_back("table ends inside a structure header at offset " + std::to_string(off));
            break;
        }
        const std::uint8_t type = table[off];
        const std::uint8_t length = table[off + 1];
        if (length < 4) {
            out.warnings.push_back("structure at offset " + std::to_string(off) + " declares a length below the 4-byte header; walk stopped");
            break;
        }
        if (table.size() - off < length) {
            out.warnings.push_back("structure at offset " + std::to_string(off) + " is truncated (declared length " + std::to_string(length) + " exceeds the remaining table)");
            break;
        }
        StringSet strings;
        size_t next = 0;
        if (!readStringSet(table, off + length, strings, next)) {
            out.warnings.push_back("structure at offset " + std::to_string(off) + " has an unterminated string table");
            break;
        }
        if (type == 127) {
            sawEnd = true;
            break;
        }
        const Reader formatted{table.subspan(off, length)};
        if (type == 2) {
            if (length >= 0x06 && !out.boardProduct.hasValue()) {
                out.boardManufacturer = stringField(formatted, 0x04, strings, "board manufacturer");
                out.boardProduct = stringField(formatted, 0x05, strings, "board product");
            }
        } else if (type == 3) {
            if (length >= 0x06 && !out.chassisType) out.chassisType = static_cast<std::uint8_t>(formatted.u8(0x05) & 0x7F);
        } else if (type == 16) {
            if (length >= 0x0F) parseMemoryArray(formatted, out);
            else out.warnings.push_back("type 16 structure at offset " + std::to_string(off) + " is shorter than the minimum (" + std::to_string(length) + " bytes); skipped");
        } else if (type == 17) {
            if (length >= 0x15) parseMemoryDevice(formatted, strings, out);
            else out.warnings.push_back("type 17 structure at offset " + std::to_string(off) + " is shorter than the minimum (" + std::to_string(length) + " bytes); skipped");
        }
        off = next;
    }
    if (!sawEnd && out.warnings.empty() && off >= table.size()) {
        // Table ended without an end-of-table structure: allowed by some firmware, flag it.
        out.warnings.push_back("table has no end-of-table (type 127) structure");
    }
    out.complete = sawEnd;
    return out;
}

Result<SmbiosMemoryData> parseSmbiosRawFirmwareTable(std::span<const std::uint8_t> raw) {
    // RawSMBIOSData: Used20CallingMethod(1) Major(1) Minor(1) DmiRevision(1) Length(4) then the table.
    if (raw.size() < 8)
        return makeError(ErrorCode::ParseError, Subsystem::Inventory, "The SMBIOS data is too short to be valid.",
                         "buffer of " + std::to_string(raw.size()) + " bytes is smaller than the 8-byte header");
    const int major = raw[1];
    const int minor = raw[2];
    const std::uint32_t declared = static_cast<std::uint32_t>(raw[4]) | (static_cast<std::uint32_t>(raw[5]) << 8) |
                                   (static_cast<std::uint32_t>(raw[6]) << 16) | (static_cast<std::uint32_t>(raw[7]) << 24);
    if (major < 2)
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Inventory, "The SMBIOS version is not supported.",
                         "SMBIOS major version " + std::to_string(major));
    const size_t available = raw.size() - 8;
    size_t use = declared;
    std::string note;
    if (declared > available) {
        use = available;
        note = "header declares " + std::to_string(declared) + " table bytes but only " + std::to_string(available) + " were returned";
    }
    SmbiosMemoryData data = parseSmbiosStructureTable(raw.subspan(8, use), major, minor);
    if (!note.empty()) {
        data.warnings.push_back(note);
        data.complete = false;
    }
    return data;
}

}  // namespace ludoris::inventory
