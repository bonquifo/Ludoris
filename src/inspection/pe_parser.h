#pragma once
// Bounded, read-only PE/COFF parser. Never maps the image, never calls LoadLibrary, never follows pointers outside
// the file. Malformed optional structures produce notes (partial evidence) instead of failing the whole parse.
#include "byte_source.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::inspection {

struct PeLimits {
    std::uint64_t maxLfanew = 64ull * 1024 * 1024;
    int maxSections = 96;
    int maxDataDirectories = 16;
    int maxImportDescriptors = 4096;
    int maxThunksTotal = 65536;
    std::size_t maxNameLength = 512;
    int maxDelayDescriptors = 4096;
};

struct PeSection {
    std::string name;
    std::uint32_t virtualSize = 0;
    std::uint32_t virtualAddress = 0;
    std::uint32_t rawSize = 0;
    std::uint32_t rawPointer = 0;
    std::uint32_t characteristics = 0;
};

struct PeImportedFunction {
    std::string name;                       // empty when imported by ordinal
    std::optional<std::uint16_t> ordinal;
    std::uint64_t thunkFileOffset = 0;      // where the thunk entry itself lives in the file (0 = unmapped)
    std::uint32_t thunkRva = 0;
};

struct PeImportedModule {
    std::string name;                       // as written in the file (e.g. "KERNEL32.dll")
    bool delayLoaded = false;
    std::uint64_t descriptorFileOffset = 0;
    std::uint32_t descriptorRva = 0;
    int descriptorIndex = 0;
    std::vector<PeImportedFunction> functions;
    bool thunksTruncated = false;
};

struct ProtectorMarker {
    std::string sectionName;
    std::string family;                     // e.g. "UPX", "VMProtect"
};

enum class PeMachine { X86, X64, Arm64, Other };

struct PeInfo {
    std::uint16_t machineRaw = 0;
    PeMachine machine = PeMachine::Other;
    bool is64Bit = false;                   // PE32+
    std::uint32_t timeDateStamp = 0;        // not guaranteed to be a build date
    std::uint16_t fileCharacteristics = 0;
    bool isDll = false;
    std::uint16_t subsystem = 0;
    std::uint16_t dllCharacteristics = 0;
    std::uint32_t sizeOfImage = 0;
    std::uint32_t sizeOfHeaders = 0;
    std::uint32_t entryPointRva = 0;
    std::uint64_t imageBase = 0;
    bool sizeOfImagePlausible = true;       // false above the 2 GiB loader limit

    std::vector<PeSection> sections;
    std::vector<PeImportedModule> imports;
    std::vector<PeImportedModule> delayImports;

    std::uint32_t exportFunctionCount = 0;
    std::uint32_t exportNameCount = 0;
    bool hasExports = false;
    bool hasDebugDirectory = false;         // presence only; the PDB path text is never read
    bool hasTls = false;
    bool isManaged = false;                 // CLR header present
    bool hasSecurityDirectory = false;
    std::uint32_t securityDirectorySize = 0;
    std::uint32_t exceptionRva = 0;         // the x64 exception directory (.pdata); 0 when there is none
    std::uint32_t exceptionSize = 0;
    std::uint64_t overlaySize = 0;          // bytes after the last section's raw data (includes any certificate table)
    std::vector<ProtectorMarker> protectorMarkers;

    std::uint64_t fileSize = 0;
    std::uint64_t peHeaderOffset = 0;       // e_lfanew
    std::vector<std::string> notes;         // reasons any optional structure was only partly read

    std::uint64_t totalImportedFunctions() const;
};

// Parses headers and the structures listed in PeInfo.
//  - not a PE (no MZ / no PE signature)            -> unsupported_format
//  - header truncation / impossible header values   -> parse_error
//  - too many sections                              -> limit_exceeded
Result<PeInfo> parsePe(const ByteSource& source, const PeLimits& limits = {});

// Maps an RVA to a file offset, requiring `length` file-backed bytes in the same section (or the headers).
std::optional<std::uint64_t> rvaToFileOffset(const PeInfo& pe, std::uint32_t rva, std::uint32_t length = 1);

const char* machineName(PeMachine m);

// A stretch of code and the function it belongs to: a compiler may split one function into several stretches, which the
// unwind data chains back to the first.
struct PeFunctionRange {
    std::uint32_t begin = 0, end = 0;   // RVAs; end is past the last byte
    std::uint32_t function = 0;         // RVA at which the owning function starts
};

// The x64 exception directory. Entries that cannot be read or followed are left out. Errors: unsupported (not x64),
// parse_error (no directory inside the file), limit_exceeded.
Result<std::vector<PeFunctionRange>> readFunctionRanges(const ByteSource& source, const PeInfo& pe,
                                                        std::size_t maxEntries = 4'000'000);

}  // namespace ludoris::inspection
