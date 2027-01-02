#pragma once
// B4.7: analyses one finished session and stores summaries, evidence and findings. Idempotent: running it again with the
// same algorithm versions replaces the earlier result, and the same database always produces the same JSON (ids are
// derived from the session, rule and version; no wall-clock value is part of the result).
#include "../../domain/result.h"
#include "../../storage/store.h"
#include "../model/performance_model.h"
#include "../rules/rules.h"

#include <nlohmann/json.hpp>

namespace ludoris::analysis {

class DiagnosticService {
public:
    explicit DiagnosticService(storage::Store& store, RulesConfig config = {}) : store_(store), config_(config) {}

    // Computes, stores and returns the result document (schema ludoris.analysis/1.0). With `readFrom`, another connection
    // to the same data, the computing is done there, so the store is held only while the result is written.
    Result<nlohmann::json> analyze(const SessionId& session, storage::Store* readFrom = nullptr);
    // Stored findings of the last analysis (empty list when never analysed).
    Result<nlohmann::json> findings(const SessionId& session);
    // One finding with its full evidence chain.
    Result<nlohmann::json> explain(const std::string& findingId);
    // The reversible retests suggested by the triggered findings.
    Result<nlohmann::json> retests(const SessionId& session);
    // Every stored evidence item of the session.
    Result<nlohmann::json> evidence(const SessionId& session);

private:
    storage::Store& store_;
    RulesConfig config_;
};

// The performance model stored with a recording; empty when it has none of the current version.
Result<std::optional<PerformanceModel>> loadModel(storage::Connection& db, const SessionId& session);

}  // namespace ludoris::analysis
