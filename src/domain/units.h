#pragma once
// Strongly typed units. Bytes are integer counts; elapsed time is int64 nanoseconds from a session origin;
// UTC is integer microseconds since the Unix epoch and is only for display and record timestamps.
#include <nlohmann/json.hpp>

#include <compare>
#include <cstdint>

namespace ludoris {

template <class Tag, class T>
struct Strong {
    T value{};
    constexpr Strong() = default;
    constexpr explicit Strong(T v) : value(v) {}
    auto operator<=>(const Strong&) const = default;
};

template <class Tag, class T>
void to_json(nlohmann::json& j, const Strong<Tag, T>& s) {
    j = s.value;
}
template <class Tag, class T>
void from_json(const nlohmann::json& j, Strong<Tag, T>& s) {
    s.value = j.get<T>();
}

struct ByteCountTag {};
struct ElapsedNsTag {};
struct UtcMicrosTag {};
struct MillisecondsTag {};

using ByteCount = Strong<ByteCountTag, std::int64_t>;       // bytes, never a float
using ElapsedNs = Strong<ElapsedNsTag, std::int64_t>;       // nanoseconds since the session origin (QPC-derived)
using UtcMicros = Strong<UtcMicrosTag, std::int64_t>;       // microseconds since 1970-01-01T00:00:00Z
using Milliseconds = Strong<MillisecondsTag, double>;       // frame durations as PresentMon reports them

constexpr std::int64_t kNanosPerSecond = 1'000'000'000;

}  // namespace ludoris
