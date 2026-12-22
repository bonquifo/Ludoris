#include "sha256.h"

#include "text.h"
#include "win_handle.h"

#include <windows.h>
#include <bcrypt.h>

#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace ludoris {

struct Sha256::Impl {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<unsigned char> object;
    ~Impl() {
        if (hash) BCryptDestroyHash(hash);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
};

namespace {
Error cngError(const char* what, NTSTATUS status) {
    return makeError(ErrorCode::Internal, Subsystem::Platform, "A cryptographic operation failed.",
                     std::string(what) + " returned 0x" + std::to_string(static_cast<unsigned long>(status)));
}
}  // namespace

Sha256::Sha256(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Sha256::Sha256(Sha256&&) noexcept = default;
Sha256& Sha256::operator=(Sha256&&) noexcept = default;
Sha256::~Sha256() = default;

Result<Sha256> Sha256::create() {
    auto impl = std::make_unique<Impl>();
    NTSTATUS st = BCryptOpenAlgorithmProvider(&impl->alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (st < 0) return cngError("BCryptOpenAlgorithmProvider", st);
    DWORD objectSize = 0, got = 0;
    st = BCryptGetProperty(impl->alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize), &got, 0);
    if (st < 0) return cngError("BCryptGetProperty", st);
    impl->object.resize(objectSize);
    st = BCryptCreateHash(impl->alg, &impl->hash, impl->object.data(), objectSize, nullptr, 0, 0);
    if (st < 0) return cngError("BCryptCreateHash", st);
    return Sha256(std::move(impl));
}

Status Sha256::update(const void* data, std::size_t size) {
    const auto* p = static_cast<const unsigned char*>(data);
    while (size > 0) {
        const ULONG chunk = static_cast<ULONG>(size > 0x40000000u ? 0x40000000u : size);
        const NTSTATUS st = BCryptHashData(impl_->hash, const_cast<PUCHAR>(p), chunk, 0);
        if (st < 0) return cngError("BCryptHashData", st);
        p += chunk;
        size -= chunk;
    }
    return Ok();
}

Result<std::array<std::uint8_t, 32>> Sha256::finish() {
    std::array<std::uint8_t, 32> digest{};
    const NTSTATUS st = BCryptFinishHash(impl_->hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
    if (st < 0) return cngError("BCryptFinishHash", st);
    return digest;
}

std::string toHex(const std::uint8_t* data, std::size_t size) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out.push_back(kHex[data[i] >> 4]);
        out.push_back(kHex[data[i] & 0x0F]);
    }
    return out;
}

Result<std::string> Sha256::finishHex() {
    LUDORIS_TRY(d, finish());
    return toHex(d.value().data(), d.value().size());
}

Result<std::string> sha256Hex(std::string_view data) {
    LUDORIS_TRY(h, Sha256::create());
    LUDORIS_CHECK(h.value().update(data.data(), data.size()));
    return h.value().finishHex();
}

Result<std::string> sha256FileHex(const std::filesystem::path& file, std::stop_token stop,
                                  const std::function<void(std::uint64_t)>& progress) {
    UniqueHandle f(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!f) {
        const DWORD err = GetLastError();
        const bool denied = err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION;
        return makeError(err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? ErrorCode::NotFound
                         : denied                                                    ? ErrorCode::Denied
                                                                                     : ErrorCode::IoError,
                         Subsystem::Platform, "The file could not be opened for reading.",
                         "CreateFileW failed with error " + std::to_string(err));
    }
    LUDORIS_TRY(hasher, Sha256::create());
    std::vector<unsigned char> buffer(1u << 20);
    std::uint64_t total = 0;
    for (;;) {
        if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Platform, "Hashing was canceled.");
        DWORD read = 0;
        if (!ReadFile(f.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
            return makeError(ErrorCode::IoError, Subsystem::Platform, "The file could not be read.",
                             "ReadFile failed with error " + std::to_string(GetLastError()));
        if (read == 0) break;
        LUDORIS_CHECK(hasher.value().update(buffer.data(), read));
        total += read;
        if (progress) progress(total);
    }
    return hasher.value().finishHex();
}

}  // namespace ludoris
