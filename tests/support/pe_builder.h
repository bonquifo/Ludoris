#pragma once
// Builds small, well-formed (or deliberately malformed) PE32/PE32+ images for parser tests.
// Layout: headers at 0, ".text" at RVA 0x1000, ".idata" at RVA 0x2000 (import + delay-import tables), file alignment 0x200.
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::testing {

struct PeBuilder {
    struct Dll {
        std::string name;
        std::vector<std::string> functions;   // "#12" = import by ordinal 12
    };

    bool pe32plus = true;
    std::uint16_t machine = 0x8664;
    std::uint32_t lfanew = 0x80;
    std::vector<Dll> imports;
    std::vector<Dll> delayImports;
    std::vector<std::string> extraSections;      // additional (empty) sections, e.g. ".vmp0" or "UPX0"
    struct DataSection {
        std::string name;
        std::vector<std::uint8_t> bytes;          // raw data as stored in the file
        std::uint32_t flags = 0x40000040;         // initialized data, readable
        std::uint32_t rawSizeOverride = 0;        // claim more raw bytes than are written (truncated or sparse files)
    };
    std::vector<DataSection> dataSections;        // sections with bytes, after the extra ones
    bool clrHeader = false;
    bool exportDirectory = false;
    bool tlsDirectory = false;
    bool debugDirectory = false;
    std::uint32_t overlayBytes = 0;
    std::uint32_t securityDirectorySize = 0;     // when non-zero, appended after the sections and listed in the directory
    std::uint32_t exeSalt = 0;                   // makes otherwise identical images hash differently
    // Fault injection
    int sectionCountOverride = -1;               // NumberOfSections written to the COFF header
    std::uint32_t importDirectoryRvaOverride = 0;
    std::uint32_t sizeOfImageOverride = 0;
    std::uint16_t optionalHeaderSizeOverride = 0;
    bool unterminatedDllName = false;            // fills the first DLL name with non-NUL bytes up to the end of the image
    std::uint16_t magicOverride = 0;

    std::vector<std::uint8_t> build() const;
};

namespace pe_detail {
inline void put16(std::vector<std::uint8_t>& b, std::size_t off, std::uint16_t v) {
    if (b.size() < off + 2) b.resize(off + 2);
    std::memcpy(&b[off], &v, 2);
}
inline void put32(std::vector<std::uint8_t>& b, std::size_t off, std::uint32_t v) {
    if (b.size() < off + 4) b.resize(off + 4);
    std::memcpy(&b[off], &v, 4);
}
inline void put64(std::vector<std::uint8_t>& b, std::size_t off, std::uint64_t v) {
    if (b.size() < off + 8) b.resize(off + 8);
    std::memcpy(&b[off], &v, 8);
}
inline void putStr(std::vector<std::uint8_t>& b, std::size_t off, const std::string& s, bool terminate = true) {
    const std::size_t n = s.size() + (terminate ? 1 : 0);
    if (b.size() < off + n) b.resize(off + n);
    std::memcpy(&b[off], s.data(), s.size());
    if (terminate) b[off + s.size()] = 0;
}
inline std::uint32_t alignUp(std::uint32_t v, std::uint32_t a) { return (v + a - 1) / a * a; }
}  // namespace pe_detail

inline std::vector<std::uint8_t> PeBuilder::build() const {
    using namespace pe_detail;
    const std::uint32_t ptr = pe32plus ? 8 : 4;
    const std::uint32_t optSize = pe32plus ? 240 : 224;
    const std::uint32_t sectionCount = 2 + static_cast<std::uint32_t>(extraSections.size() + dataSections.size());
    const std::uint32_t headersEnd = lfanew + 4 + 20 + optSize + sectionCount * 40;
    const std::uint32_t sizeOfHeaders = alignUp(headersEnd, 0x200);

    // ---- .idata content, built with section-relative offsets ----
    constexpr std::uint32_t kIdataRva = 0x2000;
    std::vector<std::uint8_t> idata;
    auto alloc = [&](std::uint32_t size) {
        const std::uint32_t at = static_cast<std::uint32_t>(idata.size());
        idata.resize(idata.size() + size, 0);
        return at;
    };
    struct Placed {
        std::uint32_t thunks = 0;
        std::uint32_t name = 0;
    };
    auto placeDll = [&](const Dll& d, bool unterminated) {
        Placed p;
        p.thunks = alloc((static_cast<std::uint32_t>(d.functions.size()) + 1) * ptr);
        for (std::size_t i = 0; i < d.functions.size(); ++i) {
            const std::string& fn = d.functions[i];
            std::uint64_t entry;
            if (!fn.empty() && fn[0] == '#') {
                entry = (ptr == 8 ? 0x8000000000000000ull : 0x80000000ull) | static_cast<std::uint64_t>(std::stoul(fn.substr(1)));
            } else {
                const std::uint32_t hn = alloc(static_cast<std::uint32_t>(2 + fn.size() + 1 + 1));
                putStr(idata, hn + 2, fn);
                entry = kIdataRva + hn;
            }
            if (ptr == 8) put64(idata, p.thunks + i * 8, entry);
            else put32(idata, p.thunks + i * 4, static_cast<std::uint32_t>(entry));
        }
        if (unterminated) {
            p.name = alloc(0x2000);
            std::memset(&idata[p.name], 'A', 0x2000);
        } else {
            p.name = alloc(static_cast<std::uint32_t>(d.name.size() + 1));
            putStr(idata, p.name, d.name);
        }
        return p;
    };

    std::uint32_t importDirOff = 0, delayDirOff = 0;
    if (!imports.empty()) importDirOff = alloc((static_cast<std::uint32_t>(imports.size()) + 1) * 20);
    if (!delayImports.empty()) delayDirOff = alloc((static_cast<std::uint32_t>(delayImports.size()) + 1) * 32);
    for (std::size_t i = 0; i < imports.size(); ++i) {
        const Placed p = placeDll(imports[i], unterminatedDllName && i == 0);
        const std::uint32_t d = importDirOff + static_cast<std::uint32_t>(i) * 20;
        put32(idata, d + 0, kIdataRva + p.thunks);    // OriginalFirstThunk
        put32(idata, d + 12, kIdataRva + p.name);     // Name
        put32(idata, d + 16, kIdataRva + p.thunks);   // FirstThunk
    }
    for (std::size_t i = 0; i < delayImports.size(); ++i) {
        const Placed p = placeDll(delayImports[i], false);
        const std::uint32_t d = delayDirOff + static_cast<std::uint32_t>(i) * 32;
        put32(idata, d + 0, 1);                       // Attributes: RVA based
        put32(idata, d + 4, kIdataRva + p.name);      // DllNameRVA
        put32(idata, d + 12, kIdataRva + p.thunks);   // ImportAddressTableRVA
        put32(idata, d + 16, kIdataRva + p.thunks);   // ImportNameTableRVA
    }
    // Small blocks for presence-only directories live at the end of .idata.
    const std::uint32_t exportOff = alloc(40);
    const std::uint32_t tlsOff = alloc(static_cast<std::uint32_t>(pe32plus ? 40 : 24));
    const std::uint32_t debugOff = alloc(28);
    const std::uint32_t clrOff = alloc(72);
    put32(idata, clrOff, 72);                         // IMAGE_COR20_HEADER.cb
    if (idata.size() < 8) idata.resize(8, 0);
    const std::uint32_t idataRaw = alignUp(static_cast<std::uint32_t>(idata.size()), 0x200);
    idata.resize(idataRaw, 0);

    constexpr std::uint32_t textRaw = 0x200;
    const std::uint32_t textFile = sizeOfHeaders;
    const std::uint32_t idataFile = textFile + textRaw;
    const std::uint32_t extraBase = idataFile + idataRaw;

    std::vector<std::uint8_t> b(extraBase, 0);
    b[0] = 'M';
    b[1] = 'Z';
    put32(b, 0x3C, lfanew);
    put32(b, lfanew, 0x00004550);                     // "PE\0\0"
    const std::uint32_t coff = lfanew + 4;
    put16(b, coff + 0, machine);
    put16(b, coff + 2, sectionCountOverride >= 0 ? static_cast<std::uint16_t>(sectionCountOverride) : static_cast<std::uint16_t>(sectionCount));
    put32(b, coff + 4, 0x5F000000);                   // TimeDateStamp (arbitrary)
    put16(b, coff + 16, optionalHeaderSizeOverride ? optionalHeaderSizeOverride : static_cast<std::uint16_t>(optSize));
    put16(b, coff + 18, pe32plus ? 0x0022 : 0x0102);  // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE / 32BIT_MACHINE

    const std::uint32_t opt = coff + 20;
    put16(b, opt, magicOverride ? magicOverride : (pe32plus ? 0x20B : 0x10B));
    put32(b, opt + 16, 0x1000);                        // AddressOfEntryPoint
    const std::uint32_t imageEnd = extraBase;          // not used for layout, only a sane number below
    (void)imageEnd;
    const std::uint32_t sizeOfImage = sizeOfImageOverride ? sizeOfImageOverride : 0x3000 + static_cast<std::uint32_t>(extraSections.size()) * 0x1000;
    std::uint32_t dirBase;
    if (pe32plus) {
        put64(b, opt + 24, 0x140000000ull);            // ImageBase
        put32(b, opt + 32, 0x1000);                    // SectionAlignment
        put32(b, opt + 36, 0x200);                     // FileAlignment
        put32(b, opt + 56, sizeOfImage);
        put32(b, opt + 60, sizeOfHeaders);
        put16(b, opt + 68, 3);                         // Subsystem: console
        put32(b, opt + 108, 16);                       // NumberOfRvaAndSizes
        dirBase = opt + 112;
    } else {
        put32(b, opt + 28, 0x400000);
        put32(b, opt + 32, 0x1000);
        put32(b, opt + 36, 0x200);
        put32(b, opt + 56, sizeOfImage);
        put32(b, opt + 60, sizeOfHeaders);
        put16(b, opt + 68, 3);
        put32(b, opt + 92, 16);
        dirBase = opt + 96;
    }
    auto setDir = [&](int idx, std::uint32_t rva, std::uint32_t size) {
        put32(b, dirBase + static_cast<std::uint32_t>(idx) * 8, rva);
        put32(b, dirBase + static_cast<std::uint32_t>(idx) * 8 + 4, size);
    };
    if (!imports.empty()) setDir(1, importDirectoryRvaOverride ? importDirectoryRvaOverride : kIdataRva + importDirOff, static_cast<std::uint32_t>(imports.size() + 1) * 20);
    if (exportDirectory) setDir(0, kIdataRva + exportOff, 40);
    if (tlsDirectory) setDir(9, kIdataRva + tlsOff, pe32plus ? 40 : 24);
    if (debugDirectory) setDir(6, kIdataRva + debugOff, 28);
    if (!delayImports.empty()) setDir(13, kIdataRva + delayDirOff, static_cast<std::uint32_t>(delayImports.size() + 1) * 32);
    if (clrHeader) setDir(14, kIdataRva + clrOff, 72);

    // Section table
    std::uint32_t sh = opt + optSize;
    auto section = [&](const std::string& name, std::uint32_t vsize, std::uint32_t rva, std::uint32_t rawSize, std::uint32_t rawPtr, std::uint32_t flags) {
        std::vector<std::uint8_t> tmp;
        putStr(b, sh, name.substr(0, 8), false);
        put32(b, sh + 8, vsize);
        put32(b, sh + 12, rva);
        put32(b, sh + 16, rawSize);
        put32(b, sh + 20, rawPtr);
        put32(b, sh + 36, flags);
        sh += 40;
    };
    section(".text", textRaw, 0x1000, textRaw, textFile, 0x60000020);
    section(".idata", idataRaw, 0x2000, idataRaw, idataFile, 0xC0000040);
    for (std::size_t i = 0; i < extraSections.size(); ++i)
        section(extraSections[i], 0x1000, 0x3000 + static_cast<std::uint32_t>(i) * 0x1000, 0, 0, 0xC0000080);

    std::uint32_t dataRva = 0x3000 + static_cast<std::uint32_t>(extraSections.size()) * 0x1000;
    std::uint32_t dataFile = extraBase;
    for (const auto& d : dataSections) {
        const std::uint32_t raw = d.rawSizeOverride ? d.rawSizeOverride : alignUp(static_cast<std::uint32_t>(d.bytes.size()), 0x200);
        section(d.name, raw, dataRva, raw, dataFile, d.flags);
        dataRva += alignUp(raw, 0x1000) + 0x1000;
        dataFile += raw;
    }

    // Section bodies
    b.resize(extraBase + 0, 0);
    for (std::size_t i = 0; i < textRaw; ++i) b[textFile + i] = static_cast<std::uint8_t>(0x90 + (exeSalt & 0x3));
    put32(b, textFile + 0x40, exeSalt);
    std::memcpy(&b[idataFile], idata.data(), idata.size());
    for (const auto& d : dataSections) {
        const std::size_t at = b.size();
        b.resize(at + alignUp(static_cast<std::uint32_t>(d.bytes.size()), 0x200), 0);
        if (!d.bytes.empty()) std::memcpy(&b[at], d.bytes.data(), d.bytes.size());
    }
    if (securityDirectorySize) {
        const std::uint32_t at = static_cast<std::uint32_t>(b.size());
        b.resize(at + securityDirectorySize, 0xCD);
        put32(b, dirBase + 4 * 8, at);                  // security directory uses a file offset, not an RVA
        put32(b, dirBase + 4 * 8 + 4, securityDirectorySize);
    }
    b.resize(b.size() + overlayBytes, 0xEE);
    return b;
}

}  // namespace ludoris::testing
