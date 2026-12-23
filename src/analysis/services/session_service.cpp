#include "session_service.h"

#include "../../storage/repositories.h"
#include "../metrics/downsample.h"
#include "../metrics/frame_selection.h"
#include "../sensors/sensor_series.h"

#include <algorithm>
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
    LUDORIS_TRY(session, storage::sessions::get(guard.db(), id));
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
