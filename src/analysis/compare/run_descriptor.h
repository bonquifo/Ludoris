#pragma once
// One finished session reduced to what comparison and prediction need: canonical fields and its stored metrics.
#include "../../domain/result.h"
#include "../../storage/store.h"
#include "fields.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct RunMetrics {
    std::optional<double> avgFps, onePercentLowFps, p50Ms, p95Ms, p99Ms, p999Ms, hitchCount, hitchExcessMs, coverage, activeSeconds;
    std::int64_t eligibleFrames = 0;
};
void to_json(nlohmann::json& j, const RunMetrics& m);

struct RunDescriptor {
    std::string sessionId;
    std::string gameId;
    bool imported = false;
    std::int64_t startUtc = 0;                        // microseconds; 0 when unknown
    std::string completeness;
    std::optional<double> lossShare;
    FieldMap fields;
    std::map<std::string, std::string> labels;        // display names such as gpu_name and cpu_name
    std::map<FrameDomain, RunMetrics> metrics;
};

// Loads a completed session that has stored summaries (run `sessions analyze` first).
Result<RunDescriptor> loadRunDescriptor(storage::Connection& db, const SessionId& id);

struct GameRuns {
    std::vector<RunDescriptor> runs;                  // oldest first
    std::vector<std::string> notAnalyzed;             // completed sessions without stored summaries
};
Result<GameRuns> loadGameRuns(storage::Connection& db, const GameId& game);

// The best domain both runs have: app_frame, then app_present, then displayed.
std::optional<FrameDomain> commonDomain(const std::vector<const RunDescriptor*>& runs);

}  // namespace ludoris::analysis
