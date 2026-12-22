#include "frame_metrics.h"

#include "../analysis_version.h"
#include "stat_util.h"

#include <algorithm>
#include <cmath>

namespace ludoris::analysis {

namespace {

SourceRef metricSource() { return SourceRef{"ludoris.analysis", std::string(kMetricsVersion), "process"}; }

Measured<double> okValue(double v, std::string note = {}) {
    Measured<double> m = Measured<double>::ok(v, metricSource());
    m.reason = std::move(note);
    return m;
}

Measured<double> none(const std::string& why) {
    return Measured<double>::missing(MetricStatus::NotCollected, why, metricSource());
}

Measured<double> insufficient(const std::string& why) {
    return Measured<double>::missing(MetricStatus::Unsupported, why, metricSource());
}

}  // namespace

Result<FrameMetrics> computeFrameMetrics(const FrameSeries& series, const FrameSelection& sel, const MetricsOptions& options) {
    if (options.targetFps && !(std::isfinite(*options.targetFps) && *options.targetFps > 0.0)) {
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The target frame rate must be a positive number.",
                         "targetFps is not finite and positive");
    }
    FrameMetrics m;
    m.algorithm = std::string(kMetricsVersion);
    m.convention = std::string(kPercentileConvention);
    m.domain = series.domain();
    m.windowStartNs = sel.windowStartNs;
    m.windowEndNs = sel.windowEndNs;
    m.selectedDurationMs = static_cast<double>(sel.windowEndNs - sel.windowStartNs) / 1.0e6;
    m.framesSelected = static_cast<std::int64_t>(sel.selected.size());
    m.eligibleCount = static_cast<std::int64_t>(sel.eligible.size());
    for (std::size_t i = 0; i < kExcludeReasonCount; ++i) {
        m.excluded[std::string(excludeReasonName(static_cast<ExcludeReason>(i)))] = sel.excluded[i];
        m.excludedTotal += sel.excluded[i];
    }
    m.duplicatesRemoved = series.duplicatesRemoved();
    m.lostFrames = series.lostFrames();
    m.droppedPresents = sel.droppedPresents;
    m.histogram.counts.assign(kHistogramBins, 0);

    const std::int64_t n = m.eligibleCount;
    if (n == 0) {
        const std::string why = "no eligible frame interval in the selection";
        m.activeSeconds = m.avgFps = m.p50Ms = m.p95Ms = m.p99Ms = m.p999Ms = none(why);
        m.low1PercentFps = m.low01PercentFps = m.minMs = m.maxMs = m.coverage = none(why);
        m.quality = "none";
        if (options.targetFps) {
            TargetBudgetStats t;
            t.targetFps = *options.targetFps;
            t.budgetMs = 1000.0 / t.targetFps;
            t.frameShare = t.timeShare = none(why);
            m.target = t;
        }
        return m;
    }

    std::vector<double> sorted;
    sorted.reserve(sel.eligible.size());
    CompensatedSum total;
    for (std::size_t idx : sel.eligible) {
        const double d = series.frames()[idx].durationMs;
        sorted.push_back(d);
        total.add(d);
    }
    const double sumMs = total.value();
    std::sort(sorted.begin(), sorted.end());
    const std::size_t count = sorted.size();
    auto rank = [&](std::int64_t permille) { return sorted[nearestRankIndex(count, permille, 1000)]; };

    m.activeSeconds = okValue(sumMs / 1000.0);
    m.avgFps = okValue(1000.0 * static_cast<double>(n) / sumMs);
    m.p50Ms = okValue(rank(500));
    m.p95Ms = okValue(rank(950));
    m.p99Ms = okValue(rank(990));
    m.p999Ms = okValue(rank(999), n < kMinIntervalsFor01PercentLow ? "fewer than 1000 intervals: the 99.9th percentile is not resolved" : "");
    if (n >= kMinIntervalsFor1PercentLow) m.low1PercentFps = okValue(1000.0 / m.p99Ms.value.value());
    else m.low1PercentFps = insufficient("insufficient_sample: a 1% low needs at least 100 intervals");
    if (n >= kMinIntervalsFor01PercentLow) m.low01PercentFps = okValue(1000.0 / m.p999Ms.value.value());
    else m.low01PercentFps = insufficient("insufficient_sample: a 0.1% low needs at least 1000 intervals");
    m.minMs = okValue(sorted.front());
    m.maxMs = okValue(sorted.back());

    // Coverage: eligible interval time over the selected window; clamped, and flagged when it was inconsistent.
    if (m.selectedDurationMs > 0.0) {
        m.rawCoverage = sumMs / m.selectedDurationMs;
        m.coverageInconsistent = m.rawCoverage > 1.0 + 1.0e-6 + 1.0 / m.selectedDurationMs;
        m.coverage = okValue(std::min(1.0, m.rawCoverage), m.coverageInconsistent ? "eligible time exceeds the selected window; clamped to 1" : "");
    } else {
        m.coverage = none("the selected window has no duration");
    }

    for (double d : sorted) {
        if (d >= kHistogramMaxMs) {
            ++m.histogram.overflowCount;
            m.histogram.overflowDurationMs += d;
        } else {
            std::size_t bin = static_cast<std::size_t>(d / kHistogramBinMs);
            if (bin >= kHistogramBins) bin = kHistogramBins - 1;
            ++m.histogram.counts[bin];
        }
    }

    if (options.targetFps) {
        TargetBudgetStats t;
        t.targetFps = *options.targetFps;
        t.budgetMs = 1000.0 / t.targetFps;
        CompensatedSum over;
        for (double d : sorted) {
            if (d > t.budgetMs) {
                ++t.framesOver;
                over.add(d);
            }
        }
        t.durationOverMs = over.value();
        t.frameShare = okValue(static_cast<double>(t.framesOver) / static_cast<double>(n));
        t.timeShare = okValue(t.durationOverMs / sumMs);
        m.target = t;
    }

    m.quality = n < kMinIntervalsFor1PercentLow ? "low_sample" : (n < kMinIntervalsFor01PercentLow ? "limited_tail" : "ok");
    if (m.coverageInconsistent) m.qualityNotes.push_back("coverage_inconsistent");
    else if (m.rawCoverage < 0.9) m.qualityNotes.push_back("coverage_low");
    if (series.segmentCount() > 1) m.qualityNotes.push_back("gaps_present");
    if (series.lostFrames() > 0) m.qualityNotes.push_back("lost_frames");
    return m;
}

Result<FrameMetrics> computeFrameMetrics(const FrameSeries& series, const MetricsOptions& options) {
    LUDORIS_TRY(sel, selectFrames(series, options.window));
    return computeFrameMetrics(series, sel.value(), options);
}

void to_json(nlohmann::json& j, const FrameMetrics& m) {
    j = nlohmann::json::object();
    j["algorithm"] = m.algorithm;
    j["convention"] = m.convention;
    j["domain"] = m.domain;
    j["window"] = {{"start_ns", m.windowStartNs}, {"end_ns", m.windowEndNs}, {"duration_ms", m.selectedDurationMs}};
    j["counts"] = {{"selected", m.framesSelected}, {"eligible", m.eligibleCount}, {"excluded_total", m.excludedTotal},
                   {"excluded", m.excluded}, {"duplicates_removed", m.duplicatesRemoved}, {"lost_frames", m.lostFrames},
                   {"dropped_presents", m.droppedPresents}};
    j["active_seconds"] = m.activeSeconds;
    j["avg_fps"] = m.avgFps;
    j["p50_ms"] = m.p50Ms;
    j["p95_ms"] = m.p95Ms;
    j["p99_ms"] = m.p99Ms;
    j["p999_ms"] = m.p999Ms;
    j["low_1pct_fps"] = m.low1PercentFps;
    j["low_01pct_fps"] = m.low01PercentFps;
    j["min_ms"] = m.minMs;
    j["max_ms"] = m.maxMs;
    j["coverage"] = m.coverage;
    j["coverage_inconsistent"] = m.coverageInconsistent;
    if (m.target) {
        j["target"] = {{"target_fps", m.target->targetFps}, {"budget_ms", m.target->budgetMs},
                       {"frames_over", m.target->framesOver}, {"duration_over_ms", m.target->durationOverMs},
                       {"frame_share", m.target->frameShare}, {"time_share", m.target->timeShare}};
    } else {
        j["target"] = nullptr;
    }
    j["histogram"] = {{"bin_width_ms", m.histogram.binWidthMs}, {"range_max_ms", m.histogram.rangeMaxMs},
                      {"counts", m.histogram.counts}, {"overflow_count", m.histogram.overflowCount},
                      {"overflow_duration_ms", m.histogram.overflowDurationMs}};
    j["quality"] = m.quality;
    j["quality_notes"] = m.qualityNotes;
}

}  // namespace ludoris::analysis
