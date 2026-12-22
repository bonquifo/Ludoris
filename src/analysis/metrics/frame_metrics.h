#pragma once
// B4.1: frame statistics, algorithm metrics/1.0.0 (formulas verbatim from METRICS_MEMORY.md).
//
//   n            eligible intervals;            active seconds = sum(d)/1000
//   Avg FPS      1000 * n / sum(d)              (never an average of reciprocals)
//   Pxx          nearest rank on the ascending sort, index ceil(p*n) - 1, p in {0.5, 0.95, 0.99, 0.999}
//   1% low       1000 / P99     Unknown when n < 100
//   0.1% low     1000 / P99.9   Unknown when n < 1000
//   coverage     sum(eligible d) / selected window duration, clamped to 1 and flagged when it exceeded 1
// The 1% / 0.1% low values use the percentile-reciprocal convention (label `percentile_reciprocal`), NOT the mean of the
// slowest frames that other tools use.
//
// Unknown values are Measured<double> with status `unsupported` (not enough intervals for that tail) or `not_collected`
// (no eligible interval at all) and a reason; their value is null, never 0.
#include "frame_selection.h"

#include "../../domain/measured.h"

#include <map>
#include <string>

namespace ludoris::analysis {

inline constexpr std::size_t kHistogramBins = 400;       // 0.25 ms bins covering [0, 100) ms
inline constexpr double kHistogramBinMs = 0.25;
inline constexpr double kHistogramMaxMs = 100.0;
inline constexpr std::int64_t kMinIntervalsFor1PercentLow = 100;
inline constexpr std::int64_t kMinIntervalsFor01PercentLow = 1000;

struct MetricsOptions {
    // Optional target frame rate; a goal, never assumed to be a cap. Must be finite and positive when set.
    std::optional<double> targetFps;
    // Optional contiguous selection (session nanoseconds). Default: the whole series.
    std::optional<SelectionWindow> window;
};

struct FrameHistogram {
    double binWidthMs = kHistogramBinMs;
    double rangeMaxMs = kHistogramMaxMs;
    std::vector<std::int64_t> counts;          // kHistogramBins bins; bin i covers [i*0.25, (i+1)*0.25) ms
    std::int64_t overflowCount = 0;            // intervals of 100 ms or longer
    double overflowDurationMs = 0.0;
};

struct TargetBudgetStats {
    double targetFps = 0.0;
    double budgetMs = 0.0;                     // 1000 / targetFps
    std::int64_t framesOver = 0;               // intervals strictly longer than the budget
    double durationOverMs = 0.0;               // total duration of those intervals
    Measured<double> frameShare;               // framesOver / n
    Measured<double> timeShare;                // durationOverMs / sum(d)
};

struct FrameMetrics {
    std::string algorithm;                     // metrics/1.0.0
    std::string convention;                    // percentile_reciprocal
    FrameDomain domain = FrameDomain::AppFrame;
    std::int64_t windowStartNs = 0;
    std::int64_t windowEndNs = 0;
    double selectedDurationMs = 0.0;

    std::int64_t framesSelected = 0;           // intervals in the window before eligibility
    std::int64_t eligibleCount = 0;            // n
    std::map<std::string, std::int64_t> excluded;   // every reason present, zero when unused
    std::int64_t excludedTotal = 0;
    std::int64_t duplicatesRemoved = 0;        // exact provider duplicates dropped when the series was built
    std::int64_t lostFrames = 0;               // rows skipped in the stored sequence
    std::int64_t droppedPresents = 0;          // presents never displayed, reported separately

    Measured<double> activeSeconds;
    Measured<double> avgFps;
    Measured<double> p50Ms, p95Ms, p99Ms, p999Ms;
    Measured<double> low1PercentFps;           // 1000 / P99, percentile-reciprocal
    Measured<double> low01PercentFps;          // 1000 / P99.9, percentile-reciprocal
    Measured<double> minMs, maxMs;
    Measured<double> coverage;                 // clamped to [0, 1]
    double rawCoverage = 0.0;
    bool coverageInconsistent = false;         // the raw ratio exceeded 1 beyond rounding

    std::optional<TargetBudgetStats> target;
    FrameHistogram histogram;

    // One of: none (no eligible interval), low_sample (n < 100), limited_tail (100 <= n < 1000), ok.
    std::string quality;
    std::vector<std::string> qualityNotes;     // e.g. coverage_low, coverage_inconsistent, gaps_present
};
void to_json(nlohmann::json& j, const FrameMetrics& m);

// Metrics of an already built selection (lets callers reuse one selection for several analyses).
Result<FrameMetrics> computeFrameMetrics(const FrameSeries& series, const FrameSelection& selection, const MetricsOptions& options);
Result<FrameMetrics> computeFrameMetrics(const FrameSeries& series, const MetricsOptions& options = {});

}  // namespace ludoris::analysis
