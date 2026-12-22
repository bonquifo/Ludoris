#include "frame_series.h"

#include <algorithm>
#include <set>

namespace ludoris::analysis {

FrameSeries FrameSeries::build(FrameDomain domain, std::vector<storage::FrameRow> rows) {
    FrameSeries s;
    s.domain_ = domain;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        if (rows[i].seq < rows[i - 1].seq) ++s.reorderedRows_;
    }
    std::stable_sort(rows.begin(), rows.end(), [](const storage::FrameRow& a, const storage::FrameRow& b) { return a.seq < b.seq; });

    std::set<std::int64_t> seen;
    std::int32_t segment = 0;
    bool havePrev = false;
    std::int64_t prevSeq = 0;
    std::int64_t prevNs = 0;
    s.frames_.reserve(rows.size());
    for (const storage::FrameRow& r : rows) {
        if (!seen.insert(r.seq).second) {
            ++s.duplicatesRemoved_;
            continue;
        }
        FrameRecord f;
        f.seq = r.seq;
        f.elapsedNs = r.elapsedNs;
        f.durationMs = r.durationMs;
        f.frameType = r.frameType;
        f.outcome = r.displayResult;
        f.flags = r.flags;
        bool gap = (r.flags & kFrameFlagGapBefore) != 0;
        if (havePrev) {
            if (r.seq > prevSeq + 1) {
                s.lostFrames_ += r.seq - prevSeq - 1;
                gap = true;
            }
            if (r.elapsedNs < prevNs) {
                ++s.timestampRegressions_;
                gap = true;
            }
        }
        if (gap && havePrev) ++segment;
        f.segment = segment;
        f.gapBefore = gap && havePrev;
        s.frames_.push_back(f);
        havePrev = true;
        prevSeq = r.seq;
        prevNs = r.elapsedNs;
    }
    return s;
}

Result<FrameSeries> loadFrameSeries(storage::Connection& db, const SessionId& session, std::int64_t streamSid, FrameDomain domain) {
    using storage::Statement;
    FrameSeries series;
    {
        LUDORIS_TRY(st, db.prepare("SELECT domain FROM session_streams WHERE sid = ? AND session_id = ?;"));
        st.value().bind(1, streamSid).bind(2, session.toString());
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) {
            return makeError(ErrorCode::NotFound, Subsystem::Analysis, "That frame stream does not belong to this session.",
                             "session_streams has no row for the given sid and session");
        }
        const std::string stored = st.value().text(0);
        if (stored != toString(domain)) {
            return makeError(ErrorCode::NotFound, Subsystem::Analysis, "The stream has no frames in the requested domain.",
                             "stream domain is '" + stored + "', requested '" + std::string(toString(domain)) + "'");
        }
    }
    std::vector<storage::FrameRow> rows;
    {
        LUDORIS_TRY(st, db.prepare("SELECT seq, elapsed_ns, duration_ms, frame_type, display_result, flags FROM frame_intervals "
                                   "WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?) AND stream_sid = ? ORDER BY seq;"));
        st.value().bind(1, session.toString()).bind(2, streamSid);
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            storage::FrameRow r;
            r.seq = st.value().i64(0);
            r.elapsedNs = st.value().i64(1);
            r.durationMs = st.value().f64(2);
            const auto type = parseEnum<FrameType>(st.value().text(3));
            const auto outcome = parseEnum<DisplayOutcome>(st.value().text(4));
            if (!type || !outcome) {
                return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored frame has an unknown type or display result.",
                                 "frame_intervals seq " + std::to_string(r.seq));
            }
            r.frameType = *type;
            r.displayResult = *outcome;
            r.flags = st.value().i64(5);
            rows.push_back(r);
        }
    }
    series = FrameSeries::build(domain, std::move(rows));
    series.sessionId_ = session.toString();
    series.streamSid_ = streamSid;
    return series;
}

}  // namespace ludoris::analysis
