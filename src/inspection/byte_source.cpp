#include "byte_source.h"

#include "../platform/win_handle.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace ludoris::inspection {

namespace {
Error truncated(std::uint64_t offset, std::uint64_t length, std::uint64_t size) {
    return makeError(ErrorCode::ParseError, Subsystem::Inspection, "The file is truncated or its headers point past its end.",
                     "read of " + std::to_string(length) + " bytes at offset " + std::to_string(offset) + " exceeds file size " +
                         std::to_string(size));
}
}  // namespace

Result<std::vector<std::uint8_t>> ByteSource::readBytes(std::uint64_t offset, std::size_t length) const {
    if (length > kMaxSingleRead)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "A single read exceeded the safety limit.", std::to_string(length));
    std::vector<std::uint8_t> out(length);
    LUDORIS_CHECK(read(offset, out.data(), length));
    return out;
}

Result<std::string> ByteSource::readCString(std::uint64_t offset, std::size_t maxLength) const {
    std::string out;
    std::uint8_t chunk[64];
    std::uint64_t pos = offset;
    while (out.size() <= maxLength) {
        const std::uint64_t remaining = pos < size() ? size() - pos : 0;
        if (remaining == 0) return makeError(ErrorCode::ParseError, Subsystem::Inspection, "A name runs past the end of the file.");
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(sizeof chunk, remaining));
        LUDORIS_CHECK(read(pos, chunk, n));
        for (std::size_t i = 0; i < n; ++i) {
            if (chunk[i] == 0) return out;
            if (out.size() >= maxLength)
                return makeError(ErrorCode::ParseError, Subsystem::Inspection, "A name is longer than the allowed maximum.", std::to_string(maxLength));
            out.push_back(static_cast<char>(chunk[i]));
        }
        pos += n;
    }
    return makeError(ErrorCode::ParseError, Subsystem::Inspection, "A name is longer than the allowed maximum.");
}

Result<std::uint16_t> ByteSource::readU16(std::uint64_t offset) const {
    std::uint8_t b[2];
    LUDORIS_CHECK(read(offset, b, 2));
    return static_cast<std::uint16_t>(b[0] | (b[1] << 8));
}
Result<std::uint32_t> ByteSource::readU32(std::uint64_t offset) const {
    std::uint8_t b[4];
    LUDORIS_CHECK(read(offset, b, 4));
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}
Result<std::uint64_t> ByteSource::readU64(std::uint64_t offset) const {
    LUDORIS_TRY(lo, readU32(offset));
    LUDORIS_TRY(hi, readU32(offset + 4));
    return static_cast<std::uint64_t>(lo.value()) | (static_cast<std::uint64_t>(hi.value()) << 32);
}

Result<std::unique_ptr<BoundedFileReader>> BoundedFileReader::open(const std::filesystem::path& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        const ErrorCode code = err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? ErrorCode::NotFound
                               : err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION ? ErrorCode::Denied
                                                                                              : ErrorCode::IoError;
        return makeError(code, Subsystem::Inspection,
                         code == ErrorCode::NotFound ? "The program file was not found."
                         : code == ErrorCode::Denied ? "Windows denied access to the program file."
                                                    : "The program file could not be opened.",
                         "CreateFileW error " + std::to_string(err), false,
                         code == ErrorCode::Denied ? "Check the file's permissions, or choose a copy you are allowed to read." : "");
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz)) {
        const DWORD err = GetLastError();
        CloseHandle(h);
        return makeError(ErrorCode::IoError, Subsystem::Inspection, "The program file size could not be read.", "GetFileSizeEx error " + std::to_string(err));
    }
    std::unique_ptr<BoundedFileReader> r(new BoundedFileReader());
    r->handle_ = h;
    r->size_ = static_cast<std::uint64_t>(sz.QuadPart);
    return r;
}

BoundedFileReader::~BoundedFileReader() {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
}

Status BoundedFileReader::read(std::uint64_t offset, void* destination, std::size_t length) const {
    if (length == 0) return Ok();
    if (length > kMaxSingleRead)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "A single read exceeded the safety limit.", std::to_string(length));
    LUDORIS_TRY(end, checkedAdd(offset, length));
    if (end.value() > size_) return truncated(offset, length, size_);
    auto* dst = static_cast<std::uint8_t*>(destination);
    std::size_t done = 0;
    while (done < length) {
        OVERLAPPED ov{};
        const std::uint64_t pos = offset + done;
        ov.Offset = static_cast<DWORD>(pos & 0xFFFFFFFFu);
        ov.OffsetHigh = static_cast<DWORD>(pos >> 32);
        DWORD got = 0;
        const DWORD want = static_cast<DWORD>(std::min<std::size_t>(length - done, 1u << 30));
        if (!ReadFile(static_cast<HANDLE>(handle_), dst + done, want, &got, &ov))
            return makeError(ErrorCode::IoError, Subsystem::Inspection, "The program file could not be read.", "ReadFile error " + std::to_string(GetLastError()));
        if (got == 0) return truncated(offset, length, size_);
        done += got;
    }
    return Ok();
}

}  // namespace ludoris::inspection
