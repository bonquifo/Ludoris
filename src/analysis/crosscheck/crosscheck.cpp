#include "crosscheck.h"

#include "../analysis_version.h"

#include <algorithm>
#include <cmath>

namespace ludoris::analysis::crosscheck {

namespace {

using external::ExternalFrameSeries;
using external::TimedSeries;

constexpr double kNsPerMs = 1'000'000.0;

MetricDelta makeDelta(const Measured<double>& ours, const Measured<double>& theirs) {
    MetricDelta d;
    d.ours = ours;
    d.theirs = theirs;
    if (!ours.hasValue() || !theirs.hasValue()) {
        d.differencePercent = Measured<double>::missing(MetricStatus::NotCollected, "one side is unknown");
    } else if (*theirs.value == 0.0) {
        d.differencePercent = Measured<double>::missing(MetricStatus::Invalid, "the external value is zero, a percentage is undefined");
    } else {
        d.differencePercent = Measured<double>::ok((*ours.value - *theirs.value) / *theirs.value * 100.0);
    }
    return d;
}

Measured<double> countMeasured(std::int64_t n) { return Measured<double>::ok(static_cast<double>(n)); }

// Builds the series of an external log. Elapsed time is the running sum of the durations: only the durations are
// compared, so the external clock is never aligned with a Ludoris session clock.
FrameSeries seriesFromExternal(FrameDomain domain, const TimedSeries& timed) {
    std::vector<storage::FrameRow> rows;
    rows.reserve(timed.valuesMs.size());
    double elapsedMs = 0.0;
    std::int64_t seq = 0;
    for (const double ms : timed.valuesMs) {
        elapsedMs += ms;
        storage::FrameRow r;
        r.seq = seq++;
        r.elapsedNs = static_cast<std::int64_t>(std::llround(elapsedMs * kNsPerMs));
        r.durationMs = ms;
        r.displayResult = domain == FrameDomain::Displayed ? DisplayOutcome::Displayed : DisplayOutcome::Unknown;
        rows.push_back(r);
    }
    return FrameSeries::build(domain, std::move(rows));
}

std::string verdictFor(const MetricDelta& avg, const MetricDelta& p99, const CrosscheckThresholds& t) {
    if (!avg.differencePercent.hasValue()) return "not_comparable";
    const double a = std::fabs(*avg.differencePercent.value);
    const bool haveP99 = p99.differencePercent.hasValue();
    const double p = haveP99 ? std::fabs(*p99.differencePercent.value) : 0.0;
    // Without a comparable tail the average alone can never support "agree".
    if (!haveP99) return a <= t.closeAvgFpsPercent ? "close" : "differ";
    if (a <= t.agreeAvgFpsPercent && p <= t.agreeP99Percent) return "agree";
    if (a <= t.closeAvgFpsPercent && p <= t.closeP99Percent) return "close";
    return "differ";
}

struct OurStream {
    std::int64_t sid = 0;
    std::string swapchainKey;
    FrameDomain domain = FrameDomain::AppFrame;
    std::int64_t frames = 0;
};

Result<std::vector<OurStream>> listOurStreams(storage::Connection& db, const SessionId& session) {
    std::vector<OurStream> out;
    auto st = db.prepare("SELECT sid, swapchain_key, domain, (SELECT COUNT(*) FROM frame_intervals f WHERE f.stream_sid = s.sid) "
                         "FROM session_streams s WHERE session_id = ? ORDER BY sid;");
    if (!st) return st.error();
    st.value().bind(1, session.toString());
    while (true) {
        auto step = st.value().step();
        if (!step) return step.error();
        if (!step.value()) break;
        const auto domain = parseEnum<FrameDomain>(st.value().text(2));
        if (!domain) continue;   // a domain this version does not know is not compared
        OurStream s;
        s.sid = st.value().i64(0);
        s.swapchainKey = st.value().text(1);
        s.domain = *domain;
        s.frames = st.value().i64(3);
        out.push_back(std::move(s));
    }
    return out;
}

const TimedSeries* externalDomain(const ExternalFrameSeries& s, FrameDomain domain) {
    switch (domain) {
        case FrameDomain::AppFrame: return &s.appFrame;
        case FrameDomain::AppPresent: return &s.appPresent;
        case FrameDomain::Displayed: return &s.displayed;
        default: return nullptr;
    }
}

}  // namespace

void to_json(nlohmann::json& j, const MetricDelta& d) {
    j = nlohmann::json{{"ours", d.ours}, {"theirs", d.theirs}, {"differencePercent", d.differencePercent}};
}

void to_json(nlohmann::json& j, const DomainComparison& c) {
    j = nlohmann::json{{"domain", c.domain},
                       {"verdict", c.verdict},
                       {"sameWindowLikely", c.sameWindowLikely},
                       {"avgFps", c.avgFps},
                       {"p50Ms", c.p50Ms},
                       {"p95Ms", c.p95Ms},
                       {"p99Ms", c.p99Ms},
                       {"low1PercentFps", c.low1PercentFps},
                       {"activeSeconds", c.activeSeconds},
                       {"eligibleFrames", c.eligibleFrames},
                       {"notes", c.notes},
                       {"oursMetrics", c.ours},
                       {"theirsMetrics", c.theirs}};
}

void to_json(nlohmann::json& j, const CrosscheckResult& r) {
    j = nlohmann::json{{"schema", r.schema},
                       {"algorithm", r.algorithm},
                       {"convention", r.convention},
                       {"externalFormat", r.externalFormat},
                       {"externalApplicationLabel", r.externalApplicationLabel},
                       {"thresholds",
                        {{"agreeAvgFpsPercent", r.thresholds.agreeAvgFpsPercent},
                         {"agreeP99Percent", r.thresholds.agreeP99Percent},
                         {"closeAvgFpsPercent", r.thresholds.closeAvgFpsPercent},
                         {"closeP99Percent", r.thresholds.closeP99Percent},
                         {"minIntervals", r.thresholds.minIntervals},
                         {"sameWindowDurationRatio", r.thresholds.sameWindowDurationRatio}}},
                       {"domains", r.domains},
                       {"domainsOnlyInOurs", r.domainsOnlyInOurs},
                       {"domainsOnlyInTheirs", r.domainsOnlyInTheirs},
                       {"caveats", r.caveats}};
}

Result<DomainComparison> compareDomain(FrameDomain domain, const FrameSeries& ours, const TimedSeries& theirs,
                                       const CrosscheckThresholds& thresholds) {
    DomainComparison c;
    c.domain = domain;
    auto om = computeFrameMetrics(ours);
    if (!om) return om.error();
    const FrameSeries external = seriesFromExternal(domain, theirs);
    auto tm = computeFrameMetrics(external);
    if (!tm) return tm.error();
    c.ours = std::move(om).value();
    c.theirs = std::move(tm).value();

    c.avgFps = makeDelta(c.ours.avgFps, c.theirs.avgFps);
    c.p50Ms = makeDelta(c.ours.p50Ms, c.theirs.p50Ms);
    c.p95Ms = makeDelta(c.ours.p95Ms, c.theirs.p95Ms);
    c.p99Ms = makeDelta(c.ours.p99Ms, c.theirs.p99Ms);
    c.low1PercentFps = makeDelta(c.ours.low1PercentFps, c.theirs.low1PercentFps);
    c.activeSeconds = makeDelta(c.ours.activeSeconds, c.theirs.activeSeconds);
    c.eligibleFrames = makeDelta(countMeasured(c.ours.eligibleCount), countMeasured(c.theirs.eligibleCount));

    if (c.ours.eligibleCount < thresholds.minIntervals || c.theirs.eligibleCount < thresholds.minIntervals) {
        c.verdict = "not_comparable";
        c.notes.push_back("fewer than " + std::to_string(thresholds.minIntervals) + " eligible intervals on at least one side");
    } else {
        c.verdict = verdictFor(c.avgFps, c.p99Ms, thresholds);
    }

    if (c.activeSeconds.differencePercent.hasValue()) {
        c.sameWindowLikely = std::fabs(*c.activeSeconds.differencePercent.value) <= thresholds.sameWindowDurationRatio * 100.0;
    }
    if (!c.sameWindowLikely) {
        c.notes.push_back("the two logs differ in active duration by more than " +
                          std::to_string(static_cast<int>(thresholds.sameWindowDurationRatio * 100.0)) +
                          " percent; they probably do not cover the same gameplay, so this comparison is only indicative");
    }
    if (!c.low1PercentFps.differencePercent.hasValue()) {
        c.notes.push_back("the 1% low is not compared: it needs at least 100 intervals on both sides");
    }
    return c;
}

Result<CrosscheckResult> crosscheckSession(storage::Connection& db, const SessionId& session, const external::ExternalFrameLog& log,
                                           const CrosscheckOptions& options) {
    CrosscheckResult result;
    result.algorithm = std::string(kMetricsVersion);
    result.convention = std::string(kPercentileConvention);
    result.externalFormat = std::string(external::formatName(log.format));
    result.thresholds = options.thresholds;
    result.caveats = {
        "Agreement between two tools that watch the same Present events is a consistency check, not ground truth.",
        "Both sides are summarized with the same formulas (" + std::string(kMetricsVersion) + ", " + std::string(kPercentileConvention) +
            "); the 1% low here is 1000/P99, not the mean of the slowest frames that some tools report."};

    // External stream.
    const ExternalFrameSeries* chosen = nullptr;
    for (const auto& s : log.series) {
        if (options.externalProcessId && s.key.processId != *options.externalProcessId) continue;
        if (!chosen || s.presents > chosen->presents) chosen = &s;
    }
    if (!chosen) {
        return makeError(ErrorCode::NotFound, Subsystem::Analysis,
                         options.externalProcessId ? "The external log has no stream for that process id."
                                                   : "The external log contains no frame data.");
    }
    result.externalApplicationLabel = chosen->application;
    if (log.series.size() > 1 && !options.externalProcessId) {
        result.caveats.push_back("The external log has " + std::to_string(log.series.size()) +
                                 " streams; the one with the most presents was used. Pass a process id to choose another.");
    }

    auto streams = listOurStreams(db, session);
    if (!streams) return streams.error();
    if (streams.value().empty()) return makeError(ErrorCode::NotFound, Subsystem::Analysis, "The session has no recorded frame streams.");

    for (const FrameDomain domain : {FrameDomain::AppFrame, FrameDomain::AppPresent, FrameDomain::Displayed}) {
        const OurStream* best = nullptr;
        for (const OurStream& s : streams.value()) {
            if (s.domain != domain) continue;
            if (options.swapchainKey && s.swapchainKey != *options.swapchainKey) continue;
            if (!best || s.frames > best->frames) best = &s;
        }
        const TimedSeries* theirs = externalDomain(*chosen, domain);
        const bool theirsHas = theirs && !theirs->empty();
        const std::string name(toString(domain));
        if (!best && !theirsHas) continue;
        if (best && !theirsHas) {
            result.domainsOnlyInOurs.push_back(name);
            continue;
        }
        if (!best && theirsHas) {
            result.domainsOnlyInTheirs.push_back(name);
            continue;
        }
        auto series = loadFrameSeries(db, session, best->sid, domain);
        if (!series) return series.error();
        auto cmp = compareDomain(domain, series.value(), *theirs, options.thresholds);
        if (!cmp) return cmp.error();
        result.domains.push_back(std::move(cmp).value());
    }
    if (result.domains.empty()) {
        result.caveats.push_back("No frame domain exists on both sides, so nothing could be compared.");
    }
    return result;
}

}  // namespace ludoris::analysis::crosscheck
