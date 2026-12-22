#pragma once
#include "../domain/result.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace ludoris {

// Identity of a file independent of its path: volume serial + 128-bit file id. Survives rename/move on a volume.
struct FileIdentity {
    std::uint64_t volumeSerial = 0;
    std::array<std::uint8_t, 16> fileId{};
    std::int64_t size = 0;
    std::int64_t lastWriteFiletime = 0;   // 100 ns ticks since 1601-01-01
    std::int64_t creationFiletime = 0;

    std::string idString() const;         // "<volume serial hex>:<file id hex>", stable and comparable
    bool sameFileAs(const FileIdentity& o) const { return volumeSerial == o.volumeSerial && fileId == o.fileId; }
};

// Opens with FILE_READ_ATTRIBUTES and full sharing. Never modifies the file.
Result<FileIdentity> queryFileIdentity(const std::filesystem::path& file);

// Final, normalized path of an existing file or directory (symlinks/junctions resolved by the OS).
// The "\\?\" prefix is removed when the path is short enough to be used without it.
Result<std::filesystem::path> canonicalPath(const std::filesystem::path& p);

// True if the path itself carries FILE_ATTRIBUTE_REPARSE_POINT (symlink, junction, mount point).
bool isReparsePoint(const std::filesystem::path& p);

// File time conversions.
std::int64_t filetimeToUnixMicros(std::int64_t filetime100ns);

}  // namespace ludoris
