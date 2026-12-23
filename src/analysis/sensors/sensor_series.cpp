#include "sensor_series.h"

#include "../metrics/stat_util.h"

#include <algorithm>

namespace ludoris::analysis {

namespace {

// Theil-Sen over at most this many points (evenly strided), so long sessions stay O(n^2) with a small n.
constexpr std::size_t kSlopePointCap = 400;

bool inWindow(const SensorPoint& p, std::int64_t startNs, std::int64_t endNs) {
    const std::int64_t mid = p.startNs + (p.endNs - p.startNs) / 2;
    return mid >= startNs && mid < endNs;
}

std::optional<double> theilSen(const std::vector<std::pair<double, double>>& points) {
    const std::size_t stride = points.size() > kSlopePointCap ? (points.size() + kSlopePointCap - 1) / kSlopePointCap : 1;
    std::vector<std::pair<double, double>> used;
    for (std::size_t i = 0; i < points.size(); i += stride) used.push_back(points[i]);
    std::vector<double> slopes;
    for (std::size_t i = 0; i < used.size(); ++i)
        for (std::size_t j = i + 1; j < used.size(); ++j)
            if (used[j].first > used[i].first) slopes.push_back((used[j].second - used[i].second) / (used[j].first - used[i].first));
    if (slopes.empty()) return std::nullopt;
    return medianInPlace(slopes);
}

}  // namespace

ChannelStats channelStats(const SensorChannel& channel, std::int64_t startNs, std::int64_t endNs) {
    ChannelStats s;
    std::vector<double> values;
    std::vector<std::pair<double, double>> timed;   // (seconds, value)
    std::int64_t covered = 0;
    CompensatedSum sum;
    for (const auto& p : channel.points) {
        if (!inWindow(p, startNs, endNs)) continue;
        if (!p.value) {
            ++s.missing;
            continue;
        }
        values.push_back(*p.value);
        timed.emplace_back(static_cast<double>(p.startNs) / 1e9, *p.value);
        sum.add(*p.value);
        covered += std::max<std::int64_t>(0, std::min(p.endNs, endNs) - std::max(p.startNs, startNs));
    }
    s.samples = static_cast<std::int64_t>(values.size());
    if (endNs > startNs) s.coverage = std::min(1.0, static_cast<double>(covered) / static_cast<double>(endNs - startNs));
    if (values.empty()) return s;
    s.first = values.front();
    s.last = values.back();
    s.delta = values.back() - values.front();
    s.mean = sum.value() / static_cast<double>(values.size());
    s.slopePerSecond = theilSen(timed);
    std::sort(values.begin(), values.end());
    s.minimum = values.front();
    s.peak = values.back();
    s.p50 = values[nearestRankIndex(values.size(), 50, 100)];
    s.p95 = values[nearestRankIndex(values.size(), 95, 100)];
    return s;
}

std::optional<double> channelSum(const SensorChannel& channel, std::int64_t startNs, std::int64_t endNs) {
    CompensatedSum sum;
    bool any = false;
    for (const auto& p : channel.points) {
        if (!p.value || !inWindow(p, startNs, endNs)) continue;
        sum.add(*p.value);
        any = true;
    }
    if (!any) return std::nullopt;
    return sum.value();
}

Result<std::vector<SensorChannel>> loadSensorChannels(storage::Connection& db, const SessionId& session) {
    std::vector<SensorChannel> channels;
    {
        LUDORIS_TRY(st, db.prepare("SELECT channel_id, scope, entity_id, metric, unit, source FROM sensor_channels "
                                   "WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?) ORDER BY channel_id;"));
        st.value().bind(1, session.toString());
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            SensorChannel c;
            c.channelId = st.value().i64(0);
            const auto scope = parseEnum<MetricScope>(st.value().text(1));
            if (!scope) {
                return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored sensor channel has an unknown scope.",
                                 "sensor_channels channel " + std::to_string(c.channelId));
            }
            c.scope = *scope;
            c.entityId = st.value().text(2);
            c.metric = st.value().text(3);
            c.unit = st.value().text(4);
            c.source = st.value().text(5);
            channels.push_back(std::move(c));
        }
    }
    LUDORIS_TRY(st, db.prepare("SELECT channel_id, start_ns, end_ns, value FROM sensor_samples "
                               "WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?) ORDER BY channel_id, start_ns, seq;"));
    st.value().bind(1, session.toString());
    std::size_t at = 0;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        const std::int64_t id = st.value().i64(0);
        while (at < channels.size() && channels[at].channelId < id) ++at;
        if (at >= channels.size() || channels[at].channelId != id) continue;
        channels[at].points.push_back(SensorPoint{st.value().i64(1), st.value().i64(2), st.value().optF64(3)});
    }
    return channels;
}

}  // namespace ludoris::analysis
