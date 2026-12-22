#include "time.h"

#include <intrin.h>

#include <limits>

namespace ludoris {

std::optional<std::uint64_t> mulDivU64(std::uint64_t a, std::uint64_t b, std::uint64_t c) {
    if (c == 0) return std::nullopt;
    std::uint64_t hi = 0;
    const std::uint64_t lo = _umul128(a, b, &hi);
    if (hi >= c) return std::nullopt;  // quotient would not fit in 64 bits (also guards #DE in _udiv128)
    std::uint64_t remainder = 0;
    return _udiv128(hi, lo, c, &remainder);
}

Result<std::int64_t> qpcTicksToNs(std::int64_t ticks, std::int64_t frequency) {
    if (frequency <= 0)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Domain, "Invalid clock frequency.",
                         "QPC frequency must be positive, got " + std::to_string(frequency));
    const bool negative = ticks < 0;
    // Magnitude without overflowing on INT64_MIN.
    const std::uint64_t magnitude = negative ? (~static_cast<std::uint64_t>(ticks) + 1ULL) : static_cast<std::uint64_t>(ticks);
    const auto ns = mulDivU64(magnitude, static_cast<std::uint64_t>(kNanosPerSecond), static_cast<std::uint64_t>(frequency));
    constexpr auto kMax = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    if (!ns || *ns > kMax)
        return makeError(ErrorCode::Overflow, Subsystem::Domain, "Time value is too large to represent.",
                         "QPC tick delta " + std::to_string(ticks) + " at frequency " + std::to_string(frequency) +
                             " overflows int64 nanoseconds");
    const auto value = static_cast<std::int64_t>(*ns);
    return negative ? -value : value;
}

Result<ElapsedNs> elapsedSince(std::int64_t originTicks, std::int64_t ticks, std::int64_t frequency) {
    // Subtract in unsigned space to avoid signed overflow, then check the result fits.
    const std::uint64_t diff = static_cast<std::uint64_t>(ticks) - static_cast<std::uint64_t>(originTicks);
    const auto delta = static_cast<std::int64_t>(diff);
    const bool wrapped = (ticks >= originTicks) ? (delta < 0) : (delta >= 0);
    if (wrapped)
        return makeError(ErrorCode::Overflow, Subsystem::Domain, "Time value is too large to represent.",
                         "QPC tick difference overflows int64");
    LUDORIS_TRY(ns, qpcTicksToNs(delta, frequency));
    return ElapsedNs{ns.value()};
}

void to_json(nlohmann::json& j, const ClockMetadata& c) {
    j = nlohmann::json{{"qpc_frequency", c.qpcFrequency},
                       {"origin_qpc_ticks", c.originQpcTicks},
                       {"origin_utc_micros", c.originUtcMicros},
                       {"bracket_ticks", c.bracketTicks},
                       {"source", c.source}};
}

void from_json(const nlohmann::json& j, ClockMetadata& c) {
    c.qpcFrequency = j.at("qpc_frequency").get<std::int64_t>();
    c.originQpcTicks = j.at("origin_qpc_ticks").get<std::int64_t>();
    c.originUtcMicros = j.at("origin_utc_micros").get<std::int64_t>();
    c.bracketTicks = j.at("bracket_ticks").get<std::int64_t>();
    c.source = j.value("source", "QueryPerformanceCounter");
}

}  // namespace ludoris
