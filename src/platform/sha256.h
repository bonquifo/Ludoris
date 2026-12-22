#pragma once
#include "../domain/result.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>

namespace ludoris {

// Streaming SHA-256 using Windows CNG (BCrypt).
class Sha256 {
public:
    static Result<Sha256> create();
    Sha256(Sha256&&) noexcept;
    Sha256& operator=(Sha256&&) noexcept;
    ~Sha256();

    Status update(const void* data, std::size_t size);
    Result<std::array<std::uint8_t, 32>> finish();
    Result<std::string> finishHex();  // lowercase hex

private:
    struct Impl;
    explicit Sha256(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

Result<std::string> sha256Hex(std::string_view data);

// Hashes a file in 1 MiB chunks, honoring cancellation. `progress` (optional) receives bytes hashed so far.
// Opens the file read-only with full sharing; never modifies it.
Result<std::string> sha256FileHex(const std::filesystem::path& file, std::stop_token stop,
                                  const std::function<void(std::uint64_t)>& progress = {});

std::string toHex(const std::uint8_t* data, std::size_t size);

}  // namespace ludoris
