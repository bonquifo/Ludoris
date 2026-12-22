#pragma once
// Safe QPC tick -> nanosecond conversion and clock metadata. Pure computation (no OS calls).
#include "result.h"
#include "units.h"

#include <cstdint>
#include <optional>

namespace ludoris {

// floor(a * b / c) computed with a 128-bit intermediate. nullopt if c == 0 or the result exceeds 64 bits.
std::optional<std::uint64_t> mulDivU64(std::uint64_t a, std::uint64_t b, std::uint64_t c);

// Converts a (possibly negative) QPC tick delta to nanoseconds, truncating toward zero.
// Errors: InvalidArgument for frequency <= 0, Overflow when the result does not fit in int64.
Result<std::int64_t> qpcTicksToNs(std::int64_t ticks, std::int64_t frequency);

// Elapsed nanoseconds of `ticks` relative to the session origin (ticks may precede the origin -> negative).
Result<ElapsedNs> elapsedSince(std::int64_t originTicks, std::int64_t ticks, std::int64_t frequency);

// Pairing of the monotonic clock and wall-clock UTC captured at session start.
struct ClockMetadata {
    std::int64_t qpcFrequency = 0;
    std::int64_t originQpcTicks = 0;
    std::int64_t originUtcMicros = 0;
    std::int64_t bracketTicks = 0;  // uncertainty of the pairing in QPC ticks (tightest of several samples)
    std::string source = "QueryPerformanceCounter";
};
void to_json(nlohmann::json& j, const ClockMetadata& c);
void from_json(const nlohmann::json& j, ClockMetadata& c);

}  // namespace ludoris
