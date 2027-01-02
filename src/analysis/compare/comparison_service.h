#pragma once
// B5.2: measured comparison of two recorded runs, the references a run can be compared against, and the retest plan.
// Differences are reported as measured; a cause is never claimed from one pair of runs.
#include "../../domain/result.h"
#include "../../domain/uuid.h"
#include "../../storage/store.h"
#include "run_descriptor.h"

#include <nlohmann/json.hpp>

namespace ludoris::analysis {

inline constexpr const char* kComparisonVersion = "compare/1.0.0";
inline constexpr const char* kComparisonSchema = "ludoris.comparison/1.0";
// Retest reading of a single lower-render-load retest (see assessRetest).
inline constexpr double kRetestResponseGain = 0.10;     // average FPS rose at least this much: the run responded
inline constexpr double kRetestFlatGain = 0.03;         // rose at most this much: it did not

// Analyses a finished local session when it has no stored summaries yet (needs a writable store). One at a time, so two
// screens asking for the same recording do the work once. `readFrom` is as for DiagnosticService::analyze.
Status ensureAnalyzed(storage::Store& store, const SessionId& session, storage::Store* readFrom = nullptr);

// Pure comparison of two runs in their common domain. `baselineFindings` are the stored finding documents of the
// baseline, used only for the retest reading.
Result<nlohmann::json> compareRuns(const RunDescriptor& baseline, const RunDescriptor& candidate,
                                   const nlohmann::json& baselineFindings);

class ComparisonService {
public:
    explicit ComparisonService(storage::Store& store) : store_(store) {}

    // Computes and stores the comparison (the same pair replaces the earlier result).
    Result<nlohmann::json> compare(const SessionId& baseline, const SessionId& candidate);
    // Other runs of the same game that match the target's configuration, or differ from it in one thing only.
    Result<nlohmann::json> listEligibleReferences(const SessionId& target);
    // What to keep the same, what to state, and the reversible changes the findings suggest.
    Result<nlohmann::json> retestPlan(const SessionId& session);

private:
    storage::Store& store_;
};

}  // namespace ludoris::analysis
