#include "report.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/metrics/downsample.h"
#include "../analysis/sensors/sensor_series.h"
#include "../analysis/services/diagnostic_service.h"
#include "../analysis/services/session_service.h"
#include "format.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ludoris::application {
namespace {

constexpr std::size_t kChartBuckets = 480;

// Everything both screens read about one recording.
struct Loaded {
    storage::SessionRow session;
    std::string gameName;
    TestConditions conditions;
    analysis::FrameDetail detail;
    std::vector<analysis::SensorChannel> channels;
    std::optional<std::int64_t> vramTotal;
};

Result<Loaded> load(storage::Store& store, const SessionId& id) {
    Loaded out;
    {
        auto guard = store.lock();
        LUDORIS_TRY(sessionResult, storage::sessions::get(guard.db(), id));
        auto& session = sessionResult.value();
        out.session = std::move(session);
        LUDORIS_TRY(profileResult, storage::games::get(guard.db(), out.session.gameId));
        auto& profile = profileResult.value();
        out.gameName = profile.profile.displayName;
        LUDORIS_TRY(channelsResult, analysis::loadSensorChannels(guard.db(), id));
        auto& channels = channelsResult.value();
        out.channels = std::move(channels);
        if (out.session.snapshotId && out.session.adapterKey) {
            if (auto snapshot = storage::snapshots::get(guard.db(), *out.session.snapshotId))
                for (const auto& gpu : snapshot.value().gpus)
                    if (gpu.adapterKey == *out.session.adapterKey && gpu.dedicatedVramBytes.hasValue())
                        out.vramTotal = *gpu.dedicatedVramBytes.value;
        }
    }
    out.conditions = storedConditions(out.session.conditions);
    analysis::SessionService sessions(store);
    LUDORIS_TRY(detailResult, sessions.frameDetail(id));
    auto& detail = detailResult.value();
    out.detail = std::move(detail);
    return out;
}

const analysis::SensorChannel* channel(const Loaded& l, const std::string& metric) {
    for (const auto& c : l.channels)
        if (c.metric == metric && std::any_of(c.points.begin(), c.points.end(),
                                              [](const analysis::SensorPoint& p) { return p.value.has_value(); }))
            return &c;
    return nullptr;
}

std::optional<double> peak(const analysis::SensorChannel& c) {
    std::optional<double> out;
    for (const auto& p : c.points)
        if (p.value && (!out || *p.value > *out)) out = p.value;
    return out;
}

// The game's own video memory when Windows reports it per process, else what the whole card used.
void videoMemory(const Loaded& l, ReportView& view) {
    for (const auto& c : l.channels)
        if (c.metric.rfind("gpu.process.memory_dedicated_bytes.", 0) == 0)
            if (const auto value = peak(c); value && (!view.vramPeakBytes || *value > static_cast<double>(*view.vramPeakBytes))) {
                view.vramPeakBytes = static_cast<std::int64_t>(*value);
                view.vramScope = "this game";
            }
    if (view.vramPeakBytes) return;
    for (const auto& c : l.channels)
        if (c.metric.rfind("gpu.pci_", 0) == 0 && c.metric.ends_with(".memory_used_bytes"))
            if (const auto value = peak(c)) {
                view.vramPeakBytes = static_cast<std::int64_t>(*value);
                view.vramScope = "whole card";
            }
}

int severityRank(const std::string& severity) { return severity == "warning" ? 2 : severity == "notice" ? 1 : 0; }
int confidenceRank(const std::string& confidence) {
    return confidence == "observed" ? 3 : confidence == "likely" ? 2 : confidence == "possible" ? 1 : 0;
}

const analysis::HitchEvent* longestStall(const std::vector<analysis::HitchEvent>& events) {
    const auto it = std::max_element(events.begin(), events.end(), [](const auto& a, const auto& b) { return a.peakMs < b.peakMs; });
    return it == events.end() ? nullptr : &*it;
}

std::vector<Spike> spikesOf(const std::vector<analysis::HitchEvent>& events) {
    std::vector<Spike> out;
    for (const auto& e : events) out.push_back({static_cast<double>(e.peakNs) / 1e9, e.peakMs});
    return out;
}

// The reading whose sampling interval covers the moment.
std::optional<double> readingAt(const analysis::SensorChannel& c, double seconds) {
    const auto ns = static_cast<std::int64_t>(seconds * 1e9);
    for (const auto& p : c.points)
        if (ns >= p.startNs && ns <= p.endNs) return p.value;
    return std::nullopt;
}

std::optional<double> medianOf(const analysis::SensorChannel& c) {
    std::vector<double> values;
    for (const auto& p : c.points)
        if (p.value) values.push_back(*p.value);
    if (values.empty()) return std::nullopt;
    const auto mid = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), mid, values.end());
    return *mid;
}

std::string subtitleOf(const Loaded& l) {
    std::string out = l.gameName;
    if (l.session.activeDurationNs) out += " / " + duration(l.session.activeDurationNs);
    const std::string settings = fullSettingsText(l.conditions);
    if (!settings.empty()) out += " / " + settings;
    const nlohmann::json& profile = l.session.captureProfile;
    if (profile.is_object() && profile.contains("scopes") && profile["scopes"].is_object() && profile["scopes"].value("overlay", false))
        out += " / readout shown";
    return out;
}

}  // namespace

Result<ReportView> loadReport(storage::Store& store, const SessionId& id) {
    LUDORIS_CHECK(analysis::ensureAnalyzed(store, id));
    LUDORIS_TRY(loadedResult, load(store, id));
    auto& loaded = loadedResult.value();
    ReportView view;
    view.session = id;
    view.game = loaded.session.gameId;
    view.gameName = loaded.gameName;
    view.subtitle = subtitleOf(loaded);
    view.detailed = loaded.session.kind == SessionKind::Detailed;
    view.targetFps = loaded.conditions.targetFps;
    view.seconds = loaded.detail.durationSeconds;

    {
        auto guard = store.lock();
        LUDORIS_TRY(runResult, analysis::loadRunDescriptor(guard.db(), id));
        auto& run = runResult.value();
        if (const auto domain = analysis::commonDomain({&run})) {
            const auto& m = run.metrics.at(*domain);
            view.avgFps = m.avgFps;
            view.onePercentLowFps = m.onePercentLowFps;
            view.p99Ms = m.p99Ms;
        }
        if (const auto shown = run.metrics.find(FrameDomain::Displayed); shown != run.metrics.end()) {
            view.shownFps = shown->second.avgFps;
            view.shownOnePercentLowFps = shown->second.onePercentLowFps;
        }
        // Only frames of one application series are counted: each present appears once in it.
        LUDORIS_TRY(st, guard.db().prepare(
                            "SELECT SUM(f.display_result = 'dropped'), COUNT(*) FROM frame_intervals f "
                            "JOIN session_streams s ON s.sid = f.stream_sid WHERE s.session_id = ?1 AND s.domain = ?2;"));
        for (const char* domain : {"app_frame", "app_present"}) {
            LUDORIS_CHECK(st.value().reset());
            st.value().bind(1, id.toString()).bind(2, std::string(domain));
            LUDORIS_TRY(row, st.value().step());
            (void)row;
            const auto total = st.value().i64(1);
            if (total > 0) {
                view.neverShownShare = static_cast<double>(st.value().i64(0)) / static_cast<double>(total);
                break;
            }
        }
    }

    const auto& frames = loaded.detail.frames;
    if (!frames.empty()) {
        std::vector<analysis::TimedValue> values;
        values.reserve(frames.size());
        for (const auto& f : frames) values.push_back({static_cast<std::int64_t>(f.seconds * 1e9), f.ms, false});
        analysis::DownsampleRequest request;
        request.startNs = values.front().tNs;
        request.endNs = std::max(values.back().tNs, request.startNs + 1);
        request.maxBuckets = kChartBuckets;
        LUDORIS_TRY(downResult, analysis::downsample(values, request));
        auto& down = downResult.value();
        for (const auto& b : down.buckets)
            view.chart.push_back({static_cast<double>(b.startNs + b.endNs) / 2e9, b.mean, b.max});
    }
    view.spikes = spikesOf(loaded.detail.hitches);
    if (!frames.empty() && view.seconds > 0) {
        double stalledMs = 0;
        for (const auto& event : loaded.detail.hitches)
            for (const auto& frame : event.evidence) stalledMs += frame.durationMs;
        view.stallShare = stalledMs / 1000.0 / view.seconds;
    }
    view.gpuBusyMedianMs = loaded.detail.medianGpuBusyMs;
    if (view.gpuBusyMedianMs && loaded.detail.medianRenderedMs && *loaded.detail.medianRenderedMs > 0)
        view.gpuBusyShare = std::clamp(*view.gpuBusyMedianMs / *loaded.detail.medianRenderedMs, 0.0, 1.0);
    videoMemory(loaded, view);
    view.vramTotalBytes = loaded.vramTotal;

    analysis::DiagnosticService diagnostics(store);
    LUDORIS_TRY(findingsResult, diagnostics.findings(id));
    auto& findings = findingsResult.value();
    const nlohmann::json* top = nullptr;
    for (const auto& f : findings) {
        if (f.value("state", "") != "triggered") continue;
        const auto rank = [](const nlohmann::json& x) {
            return severityRank(x.value("severity", "")) * 10 + confidenceRank(x.value("confidence", ""));
        };
        if (!top || rank(f) > rank(*top)) top = &f;
    }
    if (top) {
        view.headline = top->value("title", "");
        view.headlineText = top->value("plain", "");
    } else {
        view.headline = "No clear limit found";
        view.headlineText = "None of the checks that could run found a sustained limit in this recording.";
    }
    if (const auto* stall = longestStall(loaded.detail.hitches)) {
        view.inspectSeconds = static_cast<double>(stall->peakNs) / 1e9;
        view.headlineText += " The longest stall was a " + number(stall->peakMs, 1) + " ms frame at " +
                             clock(*view.inspectSeconds) + ".";
    }

    if (view.neverShownShare && *view.neverShownShare >= 0.01)
        view.notes.push_back(number(*view.neverShownShare * 100, 0) + " % of the frames the game drew never reached the screen.");
    if (frames.empty()) view.notes.push_back("No frames were recorded.");
    else if (loaded.detail.domain == FrameDomain::Displayed)
        view.notes.push_back("Times are between frames that reached the screen.");
    if (view.detailed) view.notes.push_back("Recorded with detailed tracing, which adds overhead. It is not a clean baseline.");
    if (loaded.session.completeness == "partial") view.notes.push_back("The recording is incomplete.");
    // The report stands without this section, so a failure to build it is not a failure of the report.
    if (auto observed = sessionTraits(store, id)) view.observed = std::move(observed.value());
    return view;
}

Result<TraceView> loadTrace(storage::Store& store, const SessionId& id, const TraceRequest& request) {
    LUDORIS_CHECK(analysis::ensureAnalyzed(store, id));
    LUDORIS_TRY(loadedResult, load(store, id));
    auto& loaded = loadedResult.value();
    if (loaded.detail.frames.empty())
        return makeError(ErrorCode::NotFound, Subsystem::Analysis, "This session holds no frames to inspect.");
    const auto& frames = loaded.detail.frames;

    TraceView view;
    view.session = id;
    view.game = loaded.session.gameId;
    view.subtitle = loaded.gameName + " / " +
                    (loaded.session.kind == SessionKind::Detailed
                         ? std::string("Follow-up capture") + kDot + "Detailed tracing enabled"
                         : std::string("Baseline capture") + kDot + "No detailed tracing");
    view.seconds = loaded.detail.durationSeconds;
    view.spikes = spikesOf(loaded.detail.hitches);

    const auto longestIn = [&](double from, double to) {
        const analysis::FramePoint* best = nullptr;
        for (const auto& f : frames)
            if (f.seconds >= from && f.seconds <= to && (!best || f.ms > best->ms)) best = &f;
        return best;
    };
    double center = 0;
    if (request.centerSeconds) center = *request.centerSeconds;
    else if (const auto* stall = longestStall(loaded.detail.hitches)) center = static_cast<double>(stall->peakNs) / 1e9;
    else center = longestIn(0, view.seconds)->seconds;

    const double span = std::clamp(request.spanSeconds, 0.5, 60.0);
    view.fromSeconds = std::clamp(center - span / 2, 0.0, std::max(0.0, view.seconds - span));
    view.toSeconds = view.fromSeconds + span;

    const analysis::FramePoint* selected = nullptr;
    if (request.selectedSeconds) {
        for (const auto& f : frames)
            if (!selected || std::fabs(f.seconds - *request.selectedSeconds) < std::fabs(selected->seconds - *request.selectedSeconds))
                selected = &f;
    } else {
        selected = longestIn(view.fromSeconds, view.toSeconds);
    }

    TraceTrack frameTrack{"Frame time", {}, "every frame", {}, false};
    TraceTrack gpuTrack{"GPU busy", {}, "every frame", {}, false};
    for (const auto& f : frames) {
        if (f.seconds < view.fromSeconds || f.seconds > view.toSeconds) continue;
        frameTrack.points.emplace_back(f.seconds, f.ms);
        if (f.gpuBusyMs) gpuTrack.points.emplace_back(f.seconds, *f.gpuBusyMs);
    }
    frameTrack.available = !frameTrack.points.empty();
    gpuTrack.available = !gpuTrack.points.empty();
    if (!gpuTrack.available) gpuTrack.note = "not reported for this recording";

    const auto sensorTrack = [&](const char* name, const char* metric) {
        TraceTrack track{name, {}, "one reading per second", {}, false};
        const auto* c = channel(loaded, metric);
        if (!c) {
            track.note = "not collected";
            return track;
        }
        for (const auto& p : c->points) {
            const double middle = static_cast<double>(p.startNs + p.endNs) / 2e9;
            if (p.value && static_cast<double>(p.endNs) / 1e9 >= view.fromSeconds && static_cast<double>(p.startNs) / 1e9 <= view.toSeconds)
                track.points.emplace_back(std::clamp(middle, view.fromSeconds, view.toSeconds), *p.value);
        }
        track.available = !track.points.empty();
        return track;
    };
    TraceTrack cpuTrack = sensorTrack("CPU cores in use", "cpu.process.cores");
    TraceTrack readTrack = sensorTrack("File reads", "io.process.read_bytes_per_s");

    std::vector<std::string> observations;
    if (selected) {
        view.selectedSeconds = selected->seconds;
        view.selectedMs = selected->ms;
        frameTrack.value = number(selected->ms, 1) + " ms";
        gpuTrack.value = selected->gpuBusyMs ? number(*selected->gpuBusyMs, 1) + " ms" : std::string(kDash);
        const bool slow = loaded.detail.medianMs && selected->ms > 2 * *loaded.detail.medianMs;
        if (loaded.conditions.targetFps && selected->ms > 1000.0 / *loaded.conditions.targetFps)
            view.overText = number(selected->ms - 1000.0 / *loaded.conditions.targetFps, 1) + " ms over budget";
        else if (loaded.detail.medianMs && selected->ms > *loaded.detail.medianMs)
            view.overText = number(selected->ms - *loaded.detail.medianMs, 1) + " ms above the typical frame";

        if (slow && selected->gpuBusyMs && loaded.detail.medianGpuBusyMs) {
            if (*selected->gpuBusyMs < 0.7 * selected->ms) observations.push_back("the GPU was idle for much of the frame");
            else observations.push_back("the GPU was busy for most of the frame");
        }
        if (const auto* c = channel(loaded, "cpu.process.cores")) {
            const auto now = readingAt(*c, selected->seconds);
            const auto usual = medianOf(*c);
            cpuTrack.value = now ? number(*now, 1) + " cores" : std::string(kDash);
            if (slow && now && usual && *now > 1.3 * *usual + 0.25) observations.push_back("the game used more CPU than usual");
        }
        if (const auto* c = channel(loaded, "io.process.read_bytes_per_s")) {
            const auto now = readingAt(*c, selected->seconds);
            const auto usual = medianOf(*c);
            readTrack.value = now ? number(*now / 1e6, 1) + " MB/s" : std::string(kDash);
            if (slow && now && usual && *now > 2 * *usual + 1e6) observations.push_back("file reads increased");
        }

        if (!slow) {
            view.coincided = "This frame is within the usual range for the recording.";
            view.cause = "Select a slower frame to see what happened around it.";
        } else {
            if (observations.empty()) view.coincided = "Nothing recorded at this moment stands out.";
            else {
                for (std::size_t i = 0; i < observations.size(); ++i) {
                    if (i) view.coincided += i + 1 == observations.size() ? " and " : ", ";
                    view.coincided += observations[i];
                }
                view.coincided[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(view.coincided[0])));
                view.coincided += ". CPU and file figures cover the whole second around it.";
            }
            const auto ns = static_cast<std::int64_t>(selected->seconds * 1e9);
            analysis::DiagnosticService diagnostics(store);
            LUDORIS_TRY(findingsResult, diagnostics.findings(id));
            auto& findings = findingsResult.value();
            for (const auto& f : findings) {
                const std::string rule = f.value("ruleId", "");
                if (f.value("state", "") != "triggered" || (rule != "D06" && rule != "D07" && rule != "D08" && rule != "D10" && rule != "D12")) continue;
                if (ns < f.value("startNs", std::int64_t{0}) || ns > f.value("endNs", std::int64_t{0})) continue;
                view.cause = f.value("plain", "");
                view.causeTag = f.value("confidence", "") == "likely" ? "Likely" : "Possible";
                break;
            }
            if (view.cause.empty()) {
                view.cause = "Not established. These recordings show what happened at the same time, not what held up the frame.";
                view.causeTag = "Needs another test";
            }
        }
    }
    view.tracks = {std::move(frameTrack), std::move(gpuTrack), std::move(cpuTrack), std::move(readTrack)};
    return view;
}

}  // namespace ludoris::application
