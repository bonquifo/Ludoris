#include "uuid.h"

namespace ludoris {

namespace {
constexpr char kHex[] = "0123456789abcdef";

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}  // namespace

bool Uuid::isNil() const {
    for (auto b : bytes) {
        if (b != 0) return false;
    }
    return true;
}

std::string Uuid::toString() const {
    std::string out;
    out.reserve(36);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(kHex[bytes[i] >> 4]);
        out.push_back(kHex[bytes[i] & 0x0F]);
    }
    return out;
}

std::optional<Uuid> Uuid::parse(std::string_view text) {
    if (text.size() != 36) return std::nullopt;
    Uuid u;
    int nibbleCount = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (text[i] != '-') return std::nullopt;
            continue;
        }
        const int v = hexValue(text[i]);
        if (v < 0) return std::nullopt;
        const auto byteIndex = static_cast<std::size_t>(nibbleCount / 2);
        u.bytes[byteIndex] = static_cast<std::uint8_t>((nibbleCount % 2 == 0) ? (v << 4) : (u.bytes[byteIndex] | v));
        ++nibbleCount;
    }
    if (nibbleCount != 32) return std::nullopt;
    return u;
}

Uuid Uuid::fromRandomBytes(std::array<std::uint8_t, 16> random) {
    random[6] = static_cast<std::uint8_t>((random[6] & 0x0F) | 0x40);  // version 4
    random[8] = static_cast<std::uint8_t>((random[8] & 0x3F) | 0x80);  // RFC 4122 variant
    return Uuid{random};
}

}  // namespace ludoris
