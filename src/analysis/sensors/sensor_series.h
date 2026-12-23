#pragma once
// B4.4: stored sensor channels and their samples, and window statistics over one channel.
// A sample without status `ok` has no value and never takes part in a statistic; it only lowers coverage.
#include "../../domain/dto/capture.h"
#include "../../domain/result.h"
#include "../../storage/sqlite.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct SensorPoint {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    std::optional<double> value;   // present exactly when the sample status was ok
};

struct SensorChannel {
    std::int64_t channelId = 0;
    MetricScope scope = MetricScope::System;
    std::string entityId;
    std::string metric;
    std::string unit;
    std::string source;
    std::vector<SensorPoint> points;   // ordered by start time
};

// Statistics of the `ok` values whose interval midpoint lies in [startNs, endNs). All optional values are absent when
// there is no such value (slope also needs two distinct times).
struct ChannelStats {
    std::int64_t samples = 0;          // ok values used
    std::int64_t missing = 0;          // samples in the window without a value
    std::optional<double> first, last, delta, minimum, peak, mean, p50, p95;
    std::optional<double> slopePerSecond;   // Theil-Sen (median of pairwise slopes)
    double coverage = 0.0;             // share of the window covered by ok sample intervals, clamped to [0, 1]
};

ChannelStats channelStats(const SensorChannel& channel, std::int64_t startNs, std::int64_t endNs);

// Sum of the ok values in the window (for counters delivered per interval, for example ETW bins); nullopt when none.
std::optional<double> channelSum(const SensorChannel& channel, std::int64_t startNs, std::int64_t endNs);

Result<std::vector<SensorChannel>> loadSensorChannels(storage::Connection& db, const SessionId& session);

}  // namespace ludoris::analysis
