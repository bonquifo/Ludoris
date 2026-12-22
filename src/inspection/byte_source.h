#pragma once
// Bounded, read-only access to bytes with checked arithmetic. Nothing here maps or executes an image.
#include "../domain/result.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace ludoris::inspection {

inline constexpr std::size_t kMaxSingleRead = 16u * 1024u * 1024u;   // per read call

inline Result<std::uint64_t> checkedAdd(std::uint64_t a, std::uint64_t b) {
    if (a > UINT64_MAX - b) return makeError(ErrorCode::Overflow, Subsystem::Inspection, "An offset calculation overflowed.");
    return a + b;
}
inline Result<std::uint64_t> checkedMul(std::uint64_t a, std::uint64_t b) {
    if (a != 0 && b > UINT64_MAX / a) return makeError(ErrorCode::Overflow, Subsystem::Inspection, "A size calculation overflowed.");
    return a * b;
}

// Abstract random-access byte source (a file in production, a buffer in tests).
class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual std::uint64_t size() const = 0;
    // Reads exactly `length` bytes at `offset` or fails with parse_error (truncated) / limit_exceeded.
    virtual Status read(std::uint64_t offset, void* destination, std::size_t length) const = 0;

    Result<std::vector<std::uint8_t>> readBytes(std::uint64_t offset, std::size_t length) const;
    // Reads a NUL-terminated byte string of at most `maxLength` characters. Unterminated or truncated -> parse_error.
    Result<std::string> readCString(std::uint64_t offset, std::size_t maxLength) const;
    Result<std::uint16_t> readU16(std::uint64_t offset) const;
    Result<std::uint32_t> readU32(std::uint64_t offset) const;
    Result<std::uint64_t> readU64(std::uint64_t offset) const;
};

// Opens a file GENERIC_READ with full sharing and reads at explicit offsets (OVERLAPPED), never changing the file.
class BoundedFileReader final : public ByteSource {
public:
    static Result<std::unique_ptr<BoundedFileReader>> open(const std::filesystem::path& file);
    ~BoundedFileReader() override;
    std::uint64_t size() const override { return size_; }
    Status read(std::uint64_t offset, void* destination, std::size_t length) const override;

private:
    BoundedFileReader() = default;
    void* handle_ = nullptr;   // HANDLE
    std::uint64_t size_ = 0;
};

}  // namespace ludoris::inspection
