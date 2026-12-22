#pragma once
// B4.1: an immutable, validated view of the frame intervals of ONE stream in ONE frame domain.
//
// Arrival order is the stored `seq` order. A frame starts a new segment (and is flagged `gapBefore`, because its interval
// crosses the gap) when any of these holds relative to the previous kept frame:
//   - its stored flags carry kFrameFlagGapBefore (restart, missing trace segment),
//   - its seq jumps forward by more than one (the skipped rows are counted as lost frames),
//   - its timestamp goes backwards (a clock regression; the series never joins across it).
// Rows repeating a seq that was already seen are exact provider duplicates and are dropped once (counted); equal durations
// with distinct seq are legitimate and are always kept. Rows are processed in ascending seq order whatever order they were
// supplied in; the number that were not already in order is reported.
//
// An interval ends at its frame's timestamp: it spans [elapsedNs - durationMs, elapsedNs].
#include "../../domain/dto/capture.h"
#include "../../domain/result.h"
#include "../../storage/repositories.h"
#include "../../storage/sqlite.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ludoris::analysis {

// Stored `flags` bits of a frame interval.
inline constexpr std::int64_t kFrameFlagIncomplete = 1;  // the interval is known to be incomplete (for example a truncated first interval)
inline constexpr std::int64_t kFrameFlagGapBefore = 2;   // a restart or missing segment precedes this frame

struct FrameRecord {
    std::int64_t seq = 0;
    std::int64_t elapsedNs = 0;      // session nanoseconds at the END of the interval
    double durationMs = 0.0;         // as stored; may be invalid (zero, negative, NaN, inf)
    FrameType frameType = FrameType::Unknown;
    DisplayOutcome outcome = DisplayOutcome::Unknown;
    std::int64_t flags = 0;
    std::int32_t segment = 0;        // 0-based segment ordinal
    bool gapBefore = false;          // first frame of a segment after a gap
};

class FrameSeries {
public:
    // Pure construction from stored rows (used by loadFrameSeries and by tests).
    static FrameSeries build(FrameDomain domain, std::vector<storage::FrameRow> rows);

    FrameDomain domain() const { return domain_; }
    const std::vector<FrameRecord>& frames() const { return frames_; }
    std::int64_t duplicatesRemoved() const { return duplicatesRemoved_; }
    std::int64_t lostFrames() const { return lostFrames_; }
    std::int64_t timestampRegressions() const { return timestampRegressions_; }
    std::int64_t reorderedRows() const { return reorderedRows_; }
    std::int32_t segmentCount() const { return frames_.empty() ? 0 : frames_.back().segment + 1; }
    const std::string& sessionId() const { return sessionId_; }
    std::int64_t streamSid() const { return streamSid_; }

private:
    FrameDomain domain_ = FrameDomain::AppFrame;
    std::vector<FrameRecord> frames_;
    std::int64_t duplicatesRemoved_ = 0;
    std::int64_t lostFrames_ = 0;
    std::int64_t timestampRegressions_ = 0;
    std::int64_t reorderedRows_ = 0;
    std::string sessionId_;
    std::int64_t streamSid_ = 0;
    friend Result<FrameSeries> loadFrameSeries(storage::Connection&, const SessionId&, std::int64_t, FrameDomain);
};

// Reads the frame_intervals of one stream. The stream must belong to the session and carry exactly `domain`; a stream of
// another domain yields no series (domains are never mixed). Missing optional columns are not read.
Result<FrameSeries> loadFrameSeries(storage::Connection& db, const SessionId& session, std::int64_t streamSid, FrameDomain domain);

}  // namespace ludoris::analysis
