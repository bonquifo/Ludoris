#pragma once
// Test-only helpers for the metrics tests: frame row builders and a deliberately naive, independent recomputation of the
// B4.1 statistics. The naive code shares nothing with src/analysis/metrics (no sort+index, no shared helpers).
#include "../../src/analysis/metrics/downsample.h"
#include "../../src/analysis/metrics/frame_metrics.h"
#include "../../src/analysis/metrics/frame_series.h"
#include "../../src/analysis/metrics/hitch_detector.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ludoris::analysis::testing {

constexpr std::int64_t kMs = 1'000'000;   // ns per millisecond

inline std::int64_t toNs(double ms) { return static_cast<std::int64_t>(std::llround(ms * 1.0e6)); }

// Contiguous frames: each timestamp is the previous one plus its own duration, so the intervals tile [startNs, last timestamp].
// Non-finite or non-positive durations advance the clock by nothing.
inline std::vector<storage::FrameRow> makeRows(const std::vector<double>& durationsMs, std::int64_t startNs = 0, std::int64_t firstSeq = 0) {
    std::vector<storage::FrameRow> rows;
    std::int64_t t = startNs;
    std::int64_t seq = firstSeq;
    for (double d : durationsMs) {
        if (std::isfinite(d) && d > 0.0) t += toNs(d);
        storage::FrameRow r;
        r.seq = seq++;
        r.elapsedNs = t;
        r.durationMs = d;
        r.frameType = FrameType::Application;
        r.displayResult = DisplayOutcome::Displayed;
        rows.push_back(r);
    }
    return rows;
}

inline FrameSeries makeSeries(const std::vector<double>& durationsMs, FrameDomain domain = FrameDomain::AppFrame) {
    return FrameSeries::build(domain, makeRows(durationsMs));
}

// ---- naive recomputation ----
struct NaiveStats {
    double sum = 0.0;
    double avgFps = 0.0;
    double p50 = 0.0, p95 = 0.0, p99 = 0.0, p999 = 0.0;
    double minMs = 0.0, maxMs = 0.0;
};

// Nearest-rank percentile by its definition: the smallest value v such that at least p of the values are <= v.
// p = numerator / 1000, compared in integers (count * 1000 >= numerator * n).
inline double naivePercentile(const std::vector<double>& d, std::int64_t numerator) {
    const std::int64_t n = static_cast<std::int64_t>(d.size());
    bool have = false;
    double best = 0.0;
    for (double v : d) {
        std::int64_t le = 0;
        for (double x : d) {
            if (x <= v) ++le;
        }
        if (le * 1000 >= numerator * n && (!have || v < best)) {
            best = v;
            have = true;
        }
    }
    return best;
}

inline NaiveStats naiveStats(const std::vector<double>& d) {
    NaiveStats s;
    s.minMs = d.front();
    s.maxMs = d.front();
    for (double x : d) {
        s.sum += x;
        if (x < s.minMs) s.minMs = x;
        if (x > s.maxMs) s.maxMs = x;
    }
    s.avgFps = 1000.0 * static_cast<double>(d.size()) / s.sum;
    s.p50 = naivePercentile(d, 500);
    s.p95 = naivePercentile(d, 950);
    s.p99 = naivePercentile(d, 990);
    s.p999 = naivePercentile(d, 999);
    return s;
}

}  // namespace ludoris::analysis::testing
