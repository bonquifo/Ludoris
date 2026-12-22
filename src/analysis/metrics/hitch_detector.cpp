#include "hitch_detector.h"

#include "../analysis_version.h"
#include "stat_util.h"

#include <algorithm>
#include <cmath>

namespace ludoris::analysis {

namespace {

struct Candidate {
    std::size_t index = 0;        // into series.frames()
    HitchFrameEvidence evidence;
    double excessMs = 0.0;
};

}  // namespace

Result<HitchReport> detectHitches(const FrameSeries& series, const HitchConfig& config) {
    if (config.targetFps && !(std::isfinite(*config.targetFps) && *config.targetFps > 0.0)) {
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The target frame rate must be a positive number.",
                         "targetFps is not finite and positive");
    }
    LUDORIS_TRY(selection, selectFrames(series, config.window));
    const FrameSelection& sel = selection.value();
    const auto& frames = series.frames();

    HitchReport report;
    report.algorithm = std::string(kHitchVersion);
    report.domain = series.domain();
    report.config = config;
    report.eligibleFrames = static_cast<std::int64_t>(sel.eligible.size());
    const std::optional<double> budgetMs = config.targetFps ? std::optional<double>(1000.0 / *config.targetFps) : std::nullopt;

    // Eligible frames grouped by segment (series order is time order inside a segment).
    std::vector<std::vector<std::size_t>> bySegment(static_cast<std::size_t>(std::max(series.segmentCount(), 0)));
    for (std::size_t idx : sel.eligible) bySegment[static_cast<std::size_t>(frames[idx].segment)].push_back(idx);

    if (budgetMs) {
        TargetMissSummary t;
        t.targetFps = *config.targetFps;
        t.budgetMs = *budgetMs;
        CompensatedSum over;
        for (std::size_t idx : sel.eligible) {
            if (frames[idx].durationMs > *budgetMs) {
                ++t.framesOver;
                over.add(frames[idx].durationMs);
            }
        }
        t.durationOverMs = over.value();
        t.frameShare = sel.eligible.empty() ? 0.0 : static_cast<double>(t.framesOver) / static_cast<double>(sel.eligible.size());
        if (!sel.eligible.empty()) report.targetMisses = t;
    }

    std::vector<Candidate> hits;
    std::vector<double> context;
    std::vector<double> deviations;
    for (const auto& seg : bySegment) {
        for (std::size_t pos = 0; pos < seg.size(); ++pos) {
            const std::size_t idx = seg[pos];
            const FrameRecord& f = frames[idx];
            // The floor is a necessary condition of the rule, so shorter frames need no context at all.
            if (f.durationMs < config.absoluteFloorMs) continue;

            const std::int64_t lo = f.elapsedNs - config.contextHalfWindowNs;
            const std::int64_t hi = f.elapsedNs + config.contextHalfWindowNs;
            std::size_t first = pos;
            while (first > 0 && frames[seg[first - 1]].elapsedNs >= lo) --first;
            std::size_t last = pos;
            while (last + 1 < seg.size() && frames[seg[last + 1]].elapsedNs <= hi) ++last;
            context.clear();
            for (std::size_t k = first; k <= last; ++k) {
                if (k != pos) context.push_back(frames[seg[k]].durationMs);
            }

            HitchFrameEvidence ev;
            ev.seq = f.seq;
            ev.elapsedNs = f.elapsedNs;
            ev.durationMs = f.durationMs;
            ev.contextFrames = static_cast<std::int64_t>(context.size());
            std::optional<double> median;
            double mad = 0.0;
            if (ev.contextFrames >= config.minContextFrames) {
                median = medianInPlace(context);
                deviations.clear();
                for (double x : context) deviations.push_back(std::fabs(x - *median));
                mad = medianInPlace(deviations);
            } else {
                ev.lowContext = true;
                median = budgetMs;   // the target budget stands in for the missing local baseline; MAD stays 0
            }
            ev.baselineMs = median;
            if (median) ev.madMs = mad;
            ev.thresholdMs = std::max({budgetMs ? config.budgetMultiple * *budgetMs : 0.0,
                                       median ? config.medianMultiple * *median : 0.0, config.absoluteFloorMs});
            if (median) ev.dispersionLimitMs = *median + config.madMultiple * std::max(mad, config.madFloorMs);
            const bool isHitch = f.durationMs >= ev.thresholdMs && (!ev.dispersionLimitMs || f.durationMs > *ev.dispersionLimitMs);
            if (!isHitch) continue;
            Candidate c;
            c.index = idx;
            c.evidence = ev;
            c.excessMs = median ? f.durationMs - *median : f.durationMs;
            hits.push_back(std::move(c));
        }
    }
    // Segments were walked in order, so `hits` is already in series (time) order.
    report.hitchFrames = static_cast<std::int64_t>(hits.size());

    std::int64_t prevEnd = 0;
    std::int32_t prevSegment = -1;
    for (const Candidate& c : hits) {
        const FrameRecord& f = frames[c.index];
        const std::int64_t start = intervalStartNs(f);
        const bool merge = !report.events.empty() && f.segment == prevSegment && start - prevEnd < config.mergeGapNs;
        if (!merge) {
            HitchEvent e;
            e.detector = std::string(kHitchVersion);
            e.startNs = start;
            e.peakMs = -1.0;
            report.events.push_back(std::move(e));
        }
        HitchEvent& e = report.events.back();
        e.endNs = f.elapsedNs;
        e.excessMs += c.excessMs;
        ++e.frameCount;
        e.lowContext = e.lowContext || c.evidence.lowContext;
        if (f.durationMs > e.peakMs) {
            e.peakMs = f.durationMs;
            e.peakNs = f.elapsedNs;
            e.peakSeq = f.seq;
            e.baselineMs = c.evidence.baselineMs;
        }
        e.evidence.push_back(c.evidence);
        prevEnd = f.elapsedNs;
        prevSegment = f.segment;
    }
    return report;
}

void to_json(nlohmann::json& j, const HitchReport& r) {
    auto opt = [](const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); };
    j = nlohmann::json::object();
    j["algorithm"] = r.algorithm;
    j["domain"] = r.domain;
    j["eligible_frames"] = r.eligibleFrames;
    j["hitch_frames"] = r.hitchFrames;
    j["config"] = {{"target_fps", opt(r.config.targetFps)}, {"budget_multiple", r.config.budgetMultiple},
                   {"median_multiple", r.config.medianMultiple}, {"absolute_floor_ms", r.config.absoluteFloorMs},
                   {"mad_multiple", r.config.madMultiple}, {"mad_floor_ms", r.config.madFloorMs},
                   {"context_half_window_ns", r.config.contextHalfWindowNs}, {"min_context_frames", r.config.minContextFrames},
                   {"merge_gap_ns", r.config.mergeGapNs}};
    nlohmann::json events = nlohmann::json::array();
    for (const HitchEvent& e : r.events) {
        nlohmann::json ev = nlohmann::json::array();
        for (const HitchFrameEvidence& x : e.evidence) {
            ev.push_back({{"seq", x.seq}, {"elapsed_ns", x.elapsedNs}, {"duration_ms", x.durationMs}, {"baseline_ms", opt(x.baselineMs)},
                          {"mad_ms", opt(x.madMs)}, {"context_frames", x.contextFrames}, {"threshold_ms", x.thresholdMs},
                          {"dispersion_limit_ms", opt(x.dispersionLimitMs)}, {"low_context", x.lowContext}});
        }
        events.push_back({{"detector", e.detector}, {"start_ns", e.startNs}, {"end_ns", e.endNs}, {"peak_ns", e.peakNs},
                          {"peak_seq", e.peakSeq}, {"peak_ms", e.peakMs}, {"excess_ms", e.excessMs}, {"baseline_ms", opt(e.baselineMs)},
                          {"low_context", e.lowContext}, {"frame_count", e.frameCount}, {"evidence", std::move(ev)}});
    }
    j["events"] = std::move(events);
    if (r.targetMisses) {
        j["target_misses"] = {{"target_fps", r.targetMisses->targetFps}, {"budget_ms", r.targetMisses->budgetMs},
                              {"frames_over", r.targetMisses->framesOver}, {"duration_over_ms", r.targetMisses->durationOverMs},
                              {"frame_share", r.targetMisses->frameShare}};
    } else {
        j["target_misses"] = nullptr;
    }
}

}  // namespace ludoris::analysis
