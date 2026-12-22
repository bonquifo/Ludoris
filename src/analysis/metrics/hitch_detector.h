#pragma once
// B4.3: hitch detector, algorithm hitch/1.0.0 (METRICS_MEMORY.md "Hitch events").
//
// For each eligible interval d (same selection rules as the metrics, so slow frames are never dropped before detection):
//   context   eligible neighbours of the SAME segment whose timestamp lies within +-1 s of the frame, excluding the frame
//   median    median of the context durations; MAD = median(|x - median|) (raw, not scaled)
//   hitch  <=> d >= max(1.5 * budget, 2 * median, 25 ms)  AND  d > median + 3 * max(MAD, 0.5 ms)
//   budget    1000 / targetFps; the budget term is omitted when no target is set
// When fewer than `minContextFrames` neighbours exist the context is insufficient: the target budget replaces the median
// (MAD is taken as 0, so the 0.5 ms floor applies) and the event is flagged `low_context`. With neither context nor a
// target the median is unknown and only the 25 ms floor applies (flagged `low_context`, baseline null).
// Hitch frames are then merged into events: two hitch frames of one segment whose gap (next interval start minus previous
// timestamp) is below 100 ms belong to one event; a lone hitch frame is its own event. Target misses are a separate,
// plain count of intervals over the budget and are never turned into hitches.
#include "frame_selection.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct HitchConfig {
    std::optional<double> targetFps;          // must be finite and positive when set
    std::optional<SelectionWindow> window;
    double budgetMultiple = 1.5;
    double medianMultiple = 2.0;
    double absoluteFloorMs = 25.0;
    double madMultiple = 3.0;
    double madFloorMs = 0.5;
    std::int64_t contextHalfWindowNs = 1'000'000'000;   // +-1 s
    std::int64_t minContextFrames = 10;
    std::int64_t mergeGapNs = 100'000'000;              // 100 ms
};

struct HitchFrameEvidence {
    std::int64_t seq = 0;
    std::int64_t elapsedNs = 0;               // end of the interval
    double durationMs = 0.0;
    std::optional<double> baselineMs;         // local median (or the budget when context was insufficient); null when unknown
    std::optional<double> madMs;
    std::int64_t contextFrames = 0;
    double thresholdMs = 0.0;                 // max(1.5*budget, 2*median, 25 ms)
    std::optional<double> dispersionLimitMs;  // median + 3*max(MAD, 0.5 ms); null when no baseline exists
    bool lowContext = false;
};

struct HitchEvent {
    std::string detector;                     // hitch/1.0.0
    std::int64_t startNs = 0;                 // start of the first hitch interval
    std::int64_t endNs = 0;                   // timestamp of the last hitch interval
    std::int64_t peakNs = 0;                  // timestamp of the longest interval
    std::int64_t peakSeq = 0;
    double peakMs = 0.0;
    double excessMs = 0.0;                    // sum over hitch frames of (duration - baseline); the duration itself when the baseline is unknown
    std::optional<double> baselineMs;         // baseline of the peak frame
    bool lowContext = false;                  // any member frame had insufficient context
    std::int64_t frameCount = 0;              // hitch frames merged into the event
    std::vector<HitchFrameEvidence> evidence; // one entry per hitch frame, in time order
};

struct TargetMissSummary {
    double targetFps = 0.0;
    double budgetMs = 0.0;
    std::int64_t framesOver = 0;              // eligible intervals strictly longer than the budget
    double durationOverMs = 0.0;
    double frameShare = 0.0;                  // framesOver / eligible
};

struct HitchReport {
    std::string algorithm;                    // hitch/1.0.0
    FrameDomain domain = FrameDomain::AppFrame;
    HitchConfig config;
    std::int64_t eligibleFrames = 0;
    std::int64_t hitchFrames = 0;
    std::vector<HitchEvent> events;           // ordered by start time
    std::optional<TargetMissSummary> targetMisses;   // distinct from hitches
};
void to_json(nlohmann::json& j, const HitchReport& r);

Result<HitchReport> detectHitches(const FrameSeries& series, const HitchConfig& config = {});

}  // namespace ludoris::analysis
