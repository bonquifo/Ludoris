#include "session_service.h"

#include "../windows/window_features.h"

#include "../../storage/repositories.h"
#include "../metrics/downsample.h"
#include "../metrics/frame_selection.h"
#include "../sensors/sensor_series.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace ludoris::analysis {

Result<nlohmann::json> SessionService::timeline(const SessionId& id, const TimelineRequest& r) {
    if (r.buckets < 1 || r.buckets > 10000)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The number of buckets must be between 1 and 10000.");
    if (r.fromSeconds && r.toSeconds && !(*r.toSeconds > *r.fromSeconds))
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The end of the range must be after its start.");
    const std::optional<std::int64_t> from = r.fromSeconds ? std::optional<std::int64_t>(static_cast<std::int64_t>(*r.fromSeconds * 1e9)) : std::nullopt;
    const std::optional<std::int64_t> to = r.toSeconds ? std::optional<std::int64_t>(static_cast<std::int64_t>(*r.toSeconds * 1e9)) : std::nullopt;

    auto guard = store_.lock();
    LUDORIS_TRY(sessionResult, storage::sessions::get(guard.db(), id));
    auto& session = sessionResult.value();
    (void)session;
    nlohmann::json frames = nlohmann::json::object();
    std::vector<std::pair<std::int64_t, std::string>> streams;
    {
        LUDORIS_TRY(st, guard.db().prepare("SELECT sid, domain FROM session_streams WHERE session_id = ? ORDER BY domain, sid;"));
        st.value().bind(1, id.toString());
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            streams.emplace_back(st.value().i64(0), st.value().text(1));
        }
    }
    for (const auto& [sid, domain] : streams) {
        const auto parsed = parseEnum<FrameDomain>(domain);
        if (!parsed || frames.contains(domain)) continue;
        LUDORIS_TRY(series, loadFrameSeries(guard.db(), id, sid, *parsed));
        if (series.value().frames().empty()) continue;
        DownsampleRequest request;
        for (const auto& f : series.value().frames()) request.endNs = std::max(request.endNs, f.elapsedNs);
        request.startNs = intervalStartNs(series.value().frames().front());
        if (from) request.startNs = *from;
        if (to) request.endNs = *to;
        if (request.endNs <= request.startNs) continue;
        request.maxBuckets = static_cast<std::size_t>(r.buckets);
        LUDORIS_TRY(down, downsampleFrameTimes(series.value(), request));
        frames[domain] = down.value();
    }

    LUDORIS_TRY(channels, loadSensorChannels(guard.db(), id));
    nlohmann::json sensors = nlohmann::json::array();
    for (const auto& c : channels.value()) {
        const bool detail = c.scope == MetricScope::Thread || c.metric.rfind("etw.", 0) == 0;
        if (r.channelPrefix.empty() ? detail : c.metric.rfind(r.channelPrefix, 0) != 0) continue;
        nlohmann::json points = nlohmann::json::array();
        bool any = false;
        for (const auto& p : c.points) {
            if ((from && p.endNs < *from) || (to && p.startNs > *to)) continue;
            any = any || p.value.has_value();
            points.push_back({{"startNs", p.startNs}, {"endNs", p.endNs}, {"value", p.value ? nlohmann::json(*p.value) : nlohmann::json(nullptr)}});
        }
        sensors.push_back({{"metric", c.metric}, {"entity", c.entityId}, {"unit", c.unit}, {"source", c.source},
                           {"status", any ? "ok" : "not_collected"}, {"points", points}});
    }
    return nlohmann::json{{"frames", frames}, {"sensors", sensors}};
}

Result<FrameDetail> SessionService::frameDetail(const SessionId& id) {
    auto guard = store_.lock();
    LUDORIS_TRY(sessionResult, storage::sessions::get(guard.db(), id));
    auto& session = sessionResult.value();
    TestConditions conditions;
    if (!session.conditions.empty()) {
        try {
            from_json(session.conditions, conditions);
        } catch (const std::exception& e) {
            return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The stored test conditions cannot be read.", e.what());
        }
    }

    std::int64_t streamSid = -1;
    FrameDetail out;
    {
        LUDORIS_TRY(st, guard.db().prepare("SELECT s.sid, s.domain, (SELECT COUNT(*) FROM frame_intervals f WHERE f.stream_sid = s.sid) AS n "
                                           "FROM session_streams s WHERE s.session_id = ? ORDER BY n DESC, s.sid;"));
        st.value().bind(1, id.toString());
        int best = 3;
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            const auto domain = parseEnum<FrameDomain>(st.value().text(1));
            if (!domain || st.value().i64(2) == 0) continue;
            const int rank = *domain == FrameDomain::AppFrame ? 0 : *domain == FrameDomain::AppPresent ? 1
                             : *domain == FrameDomain::Displayed ? 2 : 3;
            if (rank < best) {
                best = rank;
                streamSid = st.value().i64(0);
                out.domain = *domain;
            }
        }
    }
    if (streamSid < 0) return out;

    LUDORIS_TRY(series, loadFrameSeries(guard.db(), id, streamSid, out.domain));
    std::map<std::int64_t, double> busy, cpuBusy;
    {
        LUDORIS_TRY(st, guard.db().prepare("SELECT seq, gpu_busy_ms, cpu_busy_ms FROM frame_intervals WHERE stream_sid = ?;"));
        st.value().bind(1, streamSid);
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            if (const auto value = st.value().optF64(1)) busy[st.value().i64(0)] = *value;
            if (const auto value = st.value().optF64(2)) cpuBusy[st.value().i64(0)] = *value;
        }
    }
    std::vector<double> times, busyTimes, renderedTimes;
    // Frame generation is looked for over a few seconds of presents at a time, so a menu without it does not hide it.
    constexpr std::size_t kRunOfPresents = 600;
    std::vector<Present> run;
    const auto takeRun = [&] {
        for (const auto& r : renderedFrames(run)) {
            renderedTimes.push_back(r.ms);
            if (r.gpu) busyTimes.push_back(*r.gpu);
        }
        run.clear();
    };
    for (const auto& f : series.value().frames()) {
        if (!std::isfinite(f.durationMs) || f.durationMs <= 0) continue;
        FramePoint point;
        point.seconds = static_cast<double>(f.elapsedNs) / 1e9;
        point.ms = f.durationMs;
        if (const auto it = busy.find(f.seq); it != busy.end()) point.gpuBusyMs = it->second;
        times.push_back(point.ms);
        const auto cpu = cpuBusy.find(f.seq);
        run.push_back({point.ms, cpu == cpuBusy.end() ? std::nullopt : std::optional<double>(cpu->second), point.gpuBusyMs});
        if (run.size() == kRunOfPresents) takeRun();
        out.durationSeconds = std::max(out.durationSeconds, point.seconds);
        out.frames.push_back(point);
    }
    takeRun();
    const auto median = [](std::vector<double>& v) -> std::optional<double> {
        if (v.empty()) return std::nullopt;
        const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
        std::nth_element(v.begin(), mid, v.end());
        return *mid;
    };
    out.medianMs = median(times);
    out.medianGpuBusyMs = median(busyTimes);
    out.medianRenderedMs = median(renderedTimes);

    HitchConfig config;
    config.targetFps = conditions.targetFps;
    if (conditions.selectedSegment)
        config.window = SelectionWindow{static_cast<std::int64_t>(conditions.selectedSegment->startSeconds * 1e9),
                                        static_cast<std::int64_t>(conditions.selectedSegment->endSeconds * 1e9)};
    else if (conditions.warmupSeconds > 0)
        config.window = SelectionWindow{static_cast<std::int64_t>(conditions.warmupSeconds * 1e9), kOpenEndNs};
    // A recording shorter than the warmup has nothing to search.
    if (auto hitches = detectHitches(series.value(), config)) out.hitches = std::move(hitches.value().events);
    return out;
}

Result<SessionService::Removal> SessionService::remove(const SessionId& id) {
    std::vector<std::string> files;
    {
        auto guard = store_.lock();
        LUDORIS_TRY(row, storage::sessions::get(guard.db(), id));
        const auto state = row.value().state;
        if (state != CaptureState::Completed && state != CaptureState::Canceled && state != CaptureState::Discarded &&
            state != CaptureState::Failed && state != CaptureState::Interrupted)
            return makeError(ErrorCode::InvalidState, Subsystem::Analysis, "A session that is still being recorded cannot be deleted.");
        LUDORIS_TRY(tx, storage::Transaction::begin(guard.db()));
        LUDORIS_TRY(removed, storage::sessions::deleteWithDependents(guard.db(), id));
        LUDORIS_CHECK(tx.value().commit());
        files = std::move(removed.value());
    }
    // Files go after the commit, so a failed delete leaves only an orphan file for maintenance, never a dangling row.
    Removal out;
    for (const auto& relpath : files) {
        auto resolved = store_.root().resolve(relpath);
        if (resolved && store_.root().removeFile(resolved.value())) ++out.filesRemoved;
    }
    return out;
}

}  // namespace ludoris::analysis
