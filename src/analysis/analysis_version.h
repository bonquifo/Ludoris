#pragma once
// Versions of the deterministic analysis algorithms. Every stored analysis records these strings; a change to a
// formula or threshold bumps the matching version so an old result is never mistaken for a new one.
#include <string_view>

namespace ludoris::analysis {

inline constexpr std::string_view kMetricsVersion = "metrics/1.0.0";
inline constexpr std::string_view kHitchVersion = "hitch/1.0.0";
// Convention label carried by every metrics output and export (METRICS_MEMORY.md).
inline constexpr std::string_view kPercentileConvention = "percentile_reciprocal";

}  // namespace ludoris::analysis
