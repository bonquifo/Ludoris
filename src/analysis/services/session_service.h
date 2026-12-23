#pragma once
// B4.7: session-level queries and deletion used by the CLI (and later the UI). Listing, showing and recovering sessions
// live in storage and capture; this adds the aligned timeline and safe deletion.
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

class SessionService {
public:
    explicit SessionService(storage::Store& store) : store_(store) {}

    // Frame-time min/max/mean buckets per domain plus sensor channels, all on session nanoseconds. A channel without any
    // value is listed with status not_collected and null points, never zeros. Thread and ETW bin channels are omitted
    // unless the prefix names them.
    Result<nlohmann::json> timeline(const SessionId& session, const TimelineRequest& request = {});

    struct Removal {
        std::int64_t filesRemoved = 0;
    };
    // Deletes a session that is not being recorded, with its analysis and owned files.
    Result<Removal> remove(const SessionId& session);

private:
    storage::Store& store_;
};

}  // namespace ludoris::analysis
