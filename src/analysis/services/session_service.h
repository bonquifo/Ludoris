#pragma once
// B4.7: session-level queries and deletion used by the CLI (and later the UI). Listing, showing and recovering sessions
// live in storage and capture; this adds the aligned timeline and safe deletion.
#include "../metrics/hitch_detector.h"
#include "../../domain/result.h"
#include "../../storage/store.h"
#include "../../domain/uuid.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace ludoris::analysis {

struct TimelineRequest {
    std::int64_t buckets = 200;                    // 1..10000 frame-time buckets
    std::optional<double> fromSeconds, toSeconds;  // session clock; default the whole recording
    std::string channelPrefix;                     // only sensor metrics starting with this; empty = all
};

// One frame of the recording's main stream, for charts that need every frame.
struct FramePoint {
    double seconds = 0;                        // session clock, at the end of the interval
    double ms = 0;
    std::optional<double> gpuBusyMs;           // absent = the provider did not report it
};
struct FrameDetail {
    FrameDomain domain = FrameDomain::AppFrame;
    std::vector<FramePoint> frames;            // valid intervals only, in time order
    std::optional<double> medianMs;
    std::optional<double> medianGpuBusyMs;     // per rendered frame, where frame generation was seen
    std::optional<double> medianRenderedMs;    // of rendered frames; the same as medianMs without frame generation
    double durationSeconds = 0;
    std::vector<HitchEvent> hitches;           // the same detector and selection as the stored analysis
};

class SessionService {
public:
    explicit SessionService(storage::Store& store) : store_(store) {}

    // Frame-time min/max/mean buckets per domain plus sensor channels, all on session nanoseconds. A channel without any
    // value is listed with status not_collected and null points, never zeros. Thread and ETW bin channels are omitted
    // unless the prefix names them.
    Result<nlohmann::json> timeline(const SessionId& session, const TimelineRequest& request = {});

    // Every frame of the busiest application-frame stream (else present, else displayed), with the recording's hitches.
    // Empty frames when the session holds none (an imported record, for example).
    Result<FrameDetail> frameDetail(const SessionId& session);

    struct Removal {
        std::int64_t filesRemoved = 0;
    };
    // Deletes a session that is not being recorded, with its analysis and owned files.
    Result<Removal> remove(const SessionId& session);

private:
    storage::Store& store_;
};

}  // namespace ludoris::analysis
