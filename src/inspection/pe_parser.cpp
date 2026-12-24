#include "pe_parser.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>

namespace ludoris::inspection {

namespace {

constexpr std::uint32_t kImportDescriptorSize = 20;
constexpr std::uint32_t kDelayDescriptorSize = 32;
constexpr std::uint16_t kMagicPe32 = 0x10B;
constexpr std::uint16_t kMagicPe32Plus = 0x20B;

enum DirIndex { kDirExport = 0, kDirImport = 1, kDirException = 3, kDirSecurity = 4, kDirDebug = 6, kDirTls = 9, kDirDelayImport = 13, kDirClr = 14 };

struct DataDir {
    std::uint32_t rva = 0;
    std::uint32_t size = 0;
};

Error parseError(const std::string& user, const std::string& detail = {}) {
    return makeError(ErrorCode::ParseError, Subsystem::Inspection, user, detail);
}

std::string sanitizeName(const std::string& raw) {
    std::string out;
    for (unsigned char c : raw) out.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?');
    return out;
}

bool isPrintableAscii(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7F; });
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

PeMachine machineFromRaw(std::uint16_t m) {
    switch (m) {
        case 0x014C: return PeMachine::X86;
        case 0x8664: return PeMachine::X64;
        case 0xAA64: return PeMachine::Arm64;
        default: return PeMachine::Other;
    }
}

struct MarkerPattern {
    const char* prefix;
    const char* family;
};
constexpr MarkerPattern kMarkers[] = {
    {"upx", "UPX"},        {".vmp", "VMProtect"},   {".themida", "Themida"}, {"themida", "Themida"}, {".winlice", "WinLicense"},
    {".enigma", "Enigma"}, {".aspack", "ASPack"},   {".adata", "ASPack"},    {".petite", "Petite"},  {".mpress", "MPRESS"},
    {".nsp", "NsPack"},    {".perplex", "PELock"},  {".securom", "SecuROM"}, {".sforce", "StarForce"}, {".pec", "PECompact"},
    {"pec2", "PECompact"}, {".yp", "Yoda's Protector"}, {".taz", "PESpin"},  {".svkp", "SVKP"},
};

}  // namespace

std::uint64_t PeInfo::totalImportedFunctions() const {
    std::uint64_t n = 0;
    for (const auto& m : imports) n += m.functions.size();
    for (const auto& m : delayImports) n += m.functions.size();
    return n;
}

const char* machineName(PeMachine m) {
    switch (m) {
        case PeMachine::X86: return "x86";
        case PeMachine::X64: return "x64";
        case PeMachine::Arm64: return "arm64";
        case PeMachine::Other: return "other";
    }
    return "other";
}

std::optional<std::uint64_t> rvaToFileOffset(const PeInfo& pe, std::uint32_t rva, std::uint32_t length) {
    if (length == 0) length = 1;
    const std::uint64_t endRva = static_cast<std::uint64_t>(rva) + length;
    // Headers are mapped 1:1.
    if (endRva <= pe.sizeOfHeaders && endRva <= pe.fileSize) return rva;
    for (const auto& s : pe.sections) {
        // File-backed bytes of a section: min(VirtualSize, SizeOfRawData); a larger VirtualSize is zero-filled
        // in memory and has no bytes in the file.
        const std::uint64_t backed = s.virtualSize == 0 ? s.rawSize : std::min<std::uint64_t>(s.virtualSize, s.rawSize);
        if (rva < s.virtualAddress) continue;
        const std::uint64_t delta = static_cast<std::uint64_t>(rva) - s.virtualAddress;
        if (delta >= backed) continue;
        if (delta + length > backed) return std::nullopt;   // would cross into unbacked bytes or another section
        const std::uint64_t off = static_cast<std::uint64_t>(s.rawPointer) + delta;
        if (off + length > pe.fileSize) return std::nullopt;
        return off;
    }
    return std::nullopt;
}

namespace {

// Reads thunks (imports) for one module. `tableRva` points at an array of 4/8-byte entries ending with a zero entry.
void readThunks(const ByteSource& src, const PeInfo& pe, const PeLimits& limits, std::uint32_t tableRva, int& thunksBudget,
                std::set<std::uint32_t>& visitedTables, PeImportedModule& mod, std::vector<std::string>& notes) {
    if (tableRva == 0) {
        notes.push_back("module '" + mod.name + "' has no import table");
        return;
    }
    if (!visitedTables.insert(tableRva).second) {
        notes.push_back("module '" + mod.name + "' shares a thunk table with an earlier module; skipped to avoid double counting");
        return;
    }
    const std::uint32_t entrySize = pe.is64Bit ? 8 : 4;
    const std::uint64_t ordinalFlag = pe.is64Bit ? 0x8000000000000000ull : 0x80000000ull;
    for (std::uint32_t i = 0;; ++i) {
        if (thunksBudget <= 0) {
            mod.thunksTruncated = true;
            notes.push_back("import thunk limit reached; remaining functions were not read");
            return;
        }
        const std::uint64_t entryRva64 = static_cast<std::uint64_t>(tableRva) + static_cast<std::uint64_t>(i) * entrySize;
        if (entryRva64 > UINT32_MAX) {
            mod.thunksTruncated = true;
            return;
        }
        const std::uint32_t entryRva = static_cast<std::uint32_t>(entryRva64);
        const auto off = rvaToFileOffset(pe, entryRva, entrySize);
        if (!off) {
            mod.thunksTruncated = true;
            notes.push_back("import thunk table of '" + mod.name + "' leaves the file-backed part of the image");
            return;
        }
        std::uint64_t value = 0;
        if (pe.is64Bit) {
            auto v = src.readU64(*off);
            if (!v) { mod.thunksTruncated = true; return; }
            value = v.value();
        } else {
            auto v = src.readU32(*off);
            if (!v) { mod.thunksTruncated = true; return; }
            value = v.value();
        }
        if (value == 0) return;   // terminator
        --thunksBudget;
        PeImportedFunction fn;
        fn.thunkFileOffset = *off;
        fn.thunkRva = entryRva;
        if (value & ordinalFlag) {
            fn.ordinal = static_cast<std::uint16_t>(value & 0xFFFF);
            mod.functions.push_back(std::move(fn));
            continue;
        }
        const std::uint32_t nameRva = static_cast<std::uint32_t>(value & 0x7FFFFFFFu);
        const auto nameOff = rvaToFileOffset(pe, nameRva + 2, 1);
        if (!nameOff) {
            notes.push_back("an import name in '" + mod.name + "' points outside the file-backed image");
            continue;
        }
        auto name = src.readCString(*nameOff, limits.maxNameLength);
        if (!name || !isPrintableAscii(name.value())) {
            notes.push_back("an import name in '" + mod.name + "' is unterminated, too long or not printable text");
            continue;
        }
        fn.name = name.value();
        mod.functions.push_back(std::move(fn));
    }
}

void parseImports(const ByteSource& src, PeInfo& pe, const PeLimits& limits, const DataDir& dir) {
    const auto start = rvaToFileOffset(pe, dir.rva, kImportDescriptorSize);
    if (!start) {
        pe.notes.push_back("import directory RVA is outside all file-backed sections");
        return;
    }
    int thunkBudget = limits.maxThunksTotal;
    std::set<std::uint32_t> visited;
    for (int i = 0; i < limits.maxImportDescriptors + 1; ++i) {
        if (i == limits.maxImportDescriptors) {
            pe.notes.push_back("import descriptor limit reached; remaining modules were not read");
            return;
        }
        const std::uint32_t descRva = dir.rva + static_cast<std::uint32_t>(i) * kImportDescriptorSize;
        const auto off = rvaToFileOffset(pe, descRva, kImportDescriptorSize);
        if (!off) {
            pe.notes.push_back("import descriptor table has no terminator inside the file");
            return;
        }
        std::uint8_t raw[kImportDescriptorSize];
        if (!src.read(*off, raw, sizeof raw)) {
            pe.notes.push_back("import descriptor table is truncated");
            return;
        }
        auto u32 = [&](int at) {
            return static_cast<std::uint32_t>(raw[at]) | (static_cast<std::uint32_t>(raw[at + 1]) << 8) |
                   (static_cast<std::uint32_t>(raw[at + 2]) << 16) | (static_cast<std::uint32_t>(raw[at + 3]) << 24);
        };
        const std::uint32_t originalFirstThunk = u32(0);
        const std::uint32_t nameRva = u32(12);
        const std::uint32_t firstThunk = u32(16);
        if (originalFirstThunk == 0 && nameRva == 0 && firstThunk == 0) return;   // terminator

        PeImportedModule mod;
        mod.descriptorIndex = i;
        mod.descriptorFileOffset = *off;
        mod.descriptorRva = descRva;
        const auto nameOff = rvaToFileOffset(pe, nameRva, 1);
        if (!nameOff) {
            pe.notes.push_back("import descriptor " + std::to_string(i) + " has a module name outside the file-backed image");
            continue;
        }
        auto name = src.readCString(*nameOff, limits.maxNameLength);
        if (!name || !isPrintableAscii(name.value())) {
            pe.notes.push_back("import descriptor " + std::to_string(i) + " has an unterminated, too long or unprintable module name");
            continue;
        }
        mod.name = name.value();
        readThunks(src, pe, limits, originalFirstThunk != 0 ? originalFirstThunk : firstThunk, thunkBudget, visited, mod, pe.notes);
        pe.imports.push_back(std::move(mod));
    }
}

void parseDelayImports(const ByteSource& src, PeInfo& pe, const PeLimits& limits, const DataDir& dir) {
    const auto start = rvaToFileOffset(pe, dir.rva, kDelayDescriptorSize);
    if (!start) {
        pe.notes.push_back("delay-import directory RVA is outside all file-backed sections");
        return;
    }
    int thunkBudget = limits.maxThunksTotal;
    std::set<std::uint32_t> visited;
    for (int i = 0; i <= limits.maxDelayDescriptors; ++i) {
        if (i == limits.maxDelayDescriptors) {
            pe.notes.push_back("delay-import descriptor limit reached");
            return;
        }
        const std::uint32_t descRva = dir.rva + static_cast<std::uint32_t>(i) * kDelayDescriptorSize;
        const auto off = rvaToFileOffset(pe, descRva, kDelayDescriptorSize);
        if (!off) {
            pe.notes.push_back("delay-import descriptor table has no terminator inside the file");
            return;
        }
        std::uint8_t raw[kDelayDescriptorSize];
        if (!src.read(*off, raw, sizeof raw)) {
            pe.notes.push_back("delay-import descriptor table is truncated");
            return;
        }
        auto u32 = [&](int at) {
            return static_cast<std::uint32_t>(raw[at]) | (static_cast<std::uint32_t>(raw[at + 1]) << 8) |
                   (static_cast<std::uint32_t>(raw[at + 2]) << 16) | (static_cast<std::uint32_t>(raw[at + 3]) << 24);
        };
        const std::uint32_t attributes = u32(0);
        std::uint32_t dllName = u32(4);
        std::uint32_t importNameTable = u32(16);
        if (dllName == 0 && importNameTable == 0 && u32(12) == 0) return;   // terminator

        const bool rvaBased = (attributes & 1u) != 0;
        if (!rvaBased) {
            // Pre-VC6 descriptors hold virtual addresses; convert with the image base when plausible.
            auto toRva = [&](std::uint32_t va) -> std::uint32_t {
                return (va != 0 && va >= pe.imageBase && va - pe.imageBase <= UINT32_MAX) ? static_cast<std::uint32_t>(va - pe.imageBase) : 0;
            };
            dllName = toRva(dllName);
            importNameTable = toRva(importNameTable);
        }
        PeImportedModule mod;
        mod.delayLoaded = true;
        mod.descriptorIndex = i;
        mod.descriptorFileOffset = *off;
        mod.descriptorRva = descRva;
        const auto nameOff = dllName ? rvaToFileOffset(pe, dllName, 1) : std::nullopt;
        if (!nameOff) {
            pe.notes.push_back("delay-import descriptor " + std::to_string(i) + " has a module name outside the file-backed image");
            continue;
        }
        auto name = src.readCString(*nameOff, limits.maxNameLength);
        if (!name || !isPrintableAscii(name.value())) {
            pe.notes.push_back("delay-import descriptor " + std::to_string(i) + " has an unterminated, too long or unprintable module name");
            continue;
        }
        mod.name = name.value();
        readThunks(src, pe, limits, importNameTable, thunkBudget, visited, mod, pe.notes);
        pe.delayImports.push_back(std::move(mod));
    }
}

}  // namespace

Result<PeInfo> parsePe(const ByteSource& src, const PeLimits& limits) {
    PeInfo pe;
    pe.fileSize = src.size();

    // ---- DOS header ----
    if (src.size() < 64) return makeError(ErrorCode::UnsupportedFormat, Subsystem::Inspection, "That file is not a Windows program.", "smaller than a DOS header");
    LUDORIS_TRY(mz, src.readU16(0));
    if (mz.value() != 0x5A4D)
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Inspection, "That file is not a Windows program.", "missing MZ signature");
    LUDORIS_TRY(lfanew32, src.readU32(0x3C));
    const std::uint64_t lfanew = lfanew32.value();
    if (lfanew < 64 || lfanew > limits.maxLfanew)
        return parseError("The program's header pointer is invalid.", "e_lfanew=" + std::to_string(lfanew));
    if (lfanew + 24 > src.size()) return parseError("The program file is truncated before its Windows header.", "e_lfanew=" + std::to_string(lfanew) + " file size=" + std::to_string(src.size()));
    pe.peHeaderOffset = lfanew;

    // ---- NT signature + COFF header ----
    LUDORIS_TRY(sig, src.readU32(lfanew));
    if (sig.value() != 0x00004550)
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Inspection, "That file is not a Windows (PE) program.", "missing PE signature");
    const std::uint64_t coff = lfanew + 4;
    LUDORIS_TRY(machine, src.readU16(coff));
    LUDORIS_TRY(numSections, src.readU16(coff + 2));
    LUDORIS_TRY(timestamp, src.readU32(coff + 4));
    LUDORIS_TRY(sizeOptional, src.readU16(coff + 16));
    LUDORIS_TRY(characteristics, src.readU16(coff + 18));
    pe.machineRaw = machine.value();
    pe.machine = machineFromRaw(machine.value());
    pe.timeDateStamp = timestamp.value();
    pe.fileCharacteristics = characteristics.value();
    pe.isDll = (characteristics.value() & 0x2000) != 0;
    if (numSections.value() > limits.maxSections)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "The program declares an implausible number of sections.",
                         "NumberOfSections=" + std::to_string(numSections.value()));

    // ---- optional header ----
    const std::uint64_t opt = coff + 20;
    if (sizeOptional.value() < 2) return parseError("The program has no optional header.", "SizeOfOptionalHeader=" + std::to_string(sizeOptional.value()));
    if (opt + sizeOptional.value() > src.size()) return parseError("The program file is truncated inside its optional header.");
    LUDORIS_TRY(magic, src.readU16(opt));
    std::uint32_t fixedSize = 0;
    if (magic.value() == kMagicPe32) {
        pe.is64Bit = false;
        fixedSize = 96;
    } else if (magic.value() == kMagicPe32Plus) {
        pe.is64Bit = true;
        fixedSize = 112;
    } else {
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Inspection, "That program has an unrecognized header format.", "optional header magic 0x" + std::to_string(magic.value()));
    }
    if (sizeOptional.value() < fixedSize)
        return parseError("The program's optional header size is inconsistent.", "SizeOfOptionalHeader=" + std::to_string(sizeOptional.value()) + " < " + std::to_string(fixedSize));

    LUDORIS_TRY(entry, src.readU32(opt + 16));
    pe.entryPointRva = entry.value();
    if (pe.is64Bit) {
        LUDORIS_TRY(base, src.readU64(opt + 24));
        pe.imageBase = base.value();
    } else {
        LUDORIS_TRY(base, src.readU32(opt + 28));
        pe.imageBase = base.value();
    }
    LUDORIS_TRY(sizeOfImage, src.readU32(opt + 56));
    LUDORIS_TRY(sizeOfHeaders, src.readU32(opt + 60));
    LUDORIS_TRY(subsystem, src.readU16(opt + 68));
    LUDORIS_TRY(dllChars, src.readU16(opt + 70));
    LUDORIS_TRY(numDirs, src.readU32(opt + fixedSize - 4));
    pe.sizeOfImage = sizeOfImage.value();
    pe.sizeOfHeaders = sizeOfHeaders.value();
    pe.subsystem = subsystem.value();
    pe.dllCharacteristics = dllChars.value();
    if (pe.sizeOfImage > 0x80000000u) {
        pe.sizeOfImagePlausible = false;
        pe.notes.push_back("SizeOfImage is above 2 GiB, which Windows will not load");
    }

    std::uint32_t dirCount = numDirs.value();
    if (dirCount > static_cast<std::uint32_t>(limits.maxDataDirectories)) {
        pe.notes.push_back("NumberOfRvaAndSizes is above 16; extra data directories ignored");
        dirCount = static_cast<std::uint32_t>(limits.maxDataDirectories);
    }
    if (static_cast<std::uint64_t>(fixedSize) + static_cast<std::uint64_t>(dirCount) * 8 > sizeOptional.value()) {
        pe.notes.push_back("SizeOfOptionalHeader is too small for the declared data directories; some directories ignored");
        dirCount = (sizeOptional.value() - fixedSize) / 8;
    }
    std::vector<DataDir> dirs(16);
    for (std::uint32_t i = 0; i < dirCount; ++i) {
        LUDORIS_TRY(rva, src.readU32(opt + fixedSize + i * 8ull));
        LUDORIS_TRY(size, src.readU32(opt + fixedSize + i * 8ull + 4));
        dirs[i] = DataDir{rva.value(), size.value()};
    }

    // ---- section table ----
    const std::uint64_t sectionTable = opt + sizeOptional.value();
    if (numSections.value() == 0) pe.notes.push_back("the program declares no sections; imports cannot be located");
    for (std::uint32_t i = 0; i < numSections.value(); ++i) {
        const std::uint64_t at = sectionTable + i * 40ull;
        if (at + 40 > src.size()) return parseError("The program file is truncated inside its section table.", "section " + std::to_string(i));
        std::uint8_t raw[40];
        LUDORIS_CHECK(src.read(at, raw, sizeof raw));
        auto u32 = [&](int o) {
            return static_cast<std::uint32_t>(raw[o]) | (static_cast<std::uint32_t>(raw[o + 1]) << 8) |
                   (static_cast<std::uint32_t>(raw[o + 2]) << 16) | (static_cast<std::uint32_t>(raw[o + 3]) << 24);
        };
        PeSection s;
        std::string name(reinterpret_cast<const char*>(raw), 8);
        name = name.substr(0, name.find('\0'));
        s.name = sanitizeName(name);
        s.virtualSize = u32(8);
        s.virtualAddress = u32(12);
        s.rawSize = u32(16);
        s.rawPointer = u32(20);
        s.characteristics = u32(36);
        pe.sections.push_back(s);
    }
    // Overlap diagnostics (RVA ranges), recorded as a note; mapping stays deterministic (first section wins).
    for (std::size_t a = 0; a < pe.sections.size(); ++a) {
        for (std::size_t b = a + 1; b < pe.sections.size(); ++b) {
            const auto& x = pe.sections[a];
            const auto& y = pe.sections[b];
            const std::uint64_t xe = static_cast<std::uint64_t>(x.virtualAddress) + std::max(x.virtualSize, x.rawSize);
            const std::uint64_t ye = static_cast<std::uint64_t>(y.virtualAddress) + std::max(y.virtualSize, y.rawSize);
            if (x.virtualAddress < ye && y.virtualAddress < xe) {
                pe.notes.push_back("sections '" + x.name + "' and '" + y.name + "' overlap in memory");
                a = pe.sections.size();
                break;
            }
        }
    }

    // ---- markers, overlay ----
    std::uint64_t rawEnd = pe.sizeOfHeaders;
    for (const auto& s : pe.sections) {
        const std::uint64_t e = static_cast<std::uint64_t>(s.rawPointer) + s.rawSize;
        if (s.rawSize != 0 && e > rawEnd) rawEnd = e;
        const std::string lower = lowerAscii(s.name);
        for (const auto& m : kMarkers) {
            if (lower.rfind(m.prefix, 0) == 0) {
                pe.protectorMarkers.push_back({s.name, m.family});
                break;
            }
        }
        if (s.rawSize != 0 && static_cast<std::uint64_t>(s.rawPointer) + s.rawSize > src.size())
            pe.notes.push_back("section '" + s.name + "' extends past the end of the file");
    }
    pe.overlaySize = src.size() > rawEnd ? src.size() - rawEnd : 0;

    // ---- directory presence ----
    pe.hasExports = dirs[kDirExport].rva != 0 && dirs[kDirExport].size != 0;
    pe.hasDebugDirectory = dirs[kDirDebug].rva != 0 && dirs[kDirDebug].size != 0;
    pe.hasTls = dirs[kDirTls].rva != 0 && dirs[kDirTls].size != 0;
    pe.isManaged = dirs[kDirClr].rva != 0 && dirs[kDirClr].size != 0;
    pe.hasSecurityDirectory = dirs[kDirSecurity].rva != 0 && dirs[kDirSecurity].size != 0;   // RVA field is a file offset here
    pe.securityDirectorySize = dirs[kDirSecurity].size;
    pe.exceptionRva = dirs[kDirException].rva;
    pe.exceptionSize = dirs[kDirException].size;

    if (pe.hasExports) {
        if (const auto off = rvaToFileOffset(pe, dirs[kDirExport].rva, 40)) {
            auto functions = src.readU32(*off + 20);
            auto names = src.readU32(*off + 24);
            if (functions && names) {
                pe.exportFunctionCount = functions.value();
                pe.exportNameCount = names.value();
            }
        } else {
            pe.notes.push_back("export directory is outside the file-backed image; counts unavailable");
        }
    }

    if (!pe.sections.empty()) {
        if (dirs[kDirImport].rva != 0 && dirs[kDirImport].size != 0) parseImports(src, pe, limits, dirs[kDirImport]);
        if (dirs[kDirDelayImport].rva != 0 && dirs[kDirDelayImport].size != 0) parseDelayImports(src, pe, limits, dirs[kDirDelayImport]);
    }
    return pe;
}

Result<std::vector<PeFunctionRange>> readFunctionRanges(const ByteSource& src, const PeInfo& pe, std::size_t maxEntries) {
    constexpr std::uint32_t kEntry = 12, kMaxFunctionBytes = 16u << 20, kChainedInfo = 4;
    constexpr int kMaxChain = 32;
    if (pe.machine != PeMachine::X64)
        return makeError(ErrorCode::Unsupported, Subsystem::Inspection, "Function boundaries are read from 64-bit x86 programs only.");
    const std::size_t count = pe.exceptionSize / kEntry;
    if (count > maxEntries) return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "The program has too many functions to read.");
    const std::uint32_t bytes = static_cast<std::uint32_t>(count * kEntry);
    const auto at = count ? rvaToFileOffset(pe, pe.exceptionRva, bytes) : std::nullopt;
    if (!at) return parseError("The program's function table is missing or outside the file.");

    struct Entry {
        std::uint32_t begin, end, unwind;
    };
    const auto entryAt = [&](std::uint32_t rva) -> std::optional<Entry> {
        const auto off = rvaToFileOffset(pe, rva, kEntry);
        if (!off) return std::nullopt;
        std::uint32_t v[3];
        if (!src.read(*off, v, sizeof(v))) return std::nullopt;
        return Entry{v[0], v[1], v[2]};
    };
    // Where the function that owns this entry starts, following chained unwind data to the first stretch.
    const auto owner = [&](Entry e) -> std::optional<std::uint32_t> {
        for (int depth = 0; depth < kMaxChain; ++depth) {
            std::optional<Entry> parent;
            if (e.unwind & 1) {
                parent = entryAt(e.unwind & ~1u);
            } else {
                const auto off = rvaToFileOffset(pe, e.unwind, 4);
                if (!off) return std::nullopt;
                std::uint8_t header[4];
                if (!src.read(*off, header, sizeof(header))) return std::nullopt;
                if (!((header[0] >> 3) & kChainedInfo)) return e.begin;
                const std::uint32_t codes = (header[2] + 1u) & ~1u;   // unwind codes come in pairs
                if (e.unwind > UINT32_MAX - 4 - codes * 2) return std::nullopt;
                parent = entryAt(e.unwind + 4 + codes * 2);
            }
            if (!parent) return std::nullopt;
            e = *parent;
        }
        return std::nullopt;
    };

    std::vector<PeFunctionRange> out;
    out.reserve(count);
    std::vector<std::uint8_t> table;
    constexpr std::size_t kPerRead = 65536;   // entries
    for (std::size_t first = 0; first < count; first += kPerRead) {
        table.resize(std::min(kPerRead, count - first) * kEntry);
        LUDORIS_CHECK(src.read(*at + first * kEntry, table.data(), table.size()));
        for (std::size_t i = 0; i < table.size(); i += kEntry) {
            Entry e{};
            std::memcpy(&e.begin, table.data() + i, 4);
            std::memcpy(&e.end, table.data() + i + 4, 4);
            std::memcpy(&e.unwind, table.data() + i + 8, 4);
            if (e.begin == 0 || e.end <= e.begin || e.end - e.begin > kMaxFunctionBytes) continue;
            if (const auto function = owner(e)) out.push_back({e.begin, e.end, *function});
        }
    }
    return out;
}

}  // namespace ludoris::inspection
