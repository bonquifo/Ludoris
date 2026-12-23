#include "prediction_service.h"

#include "../../platform/uuid_gen.h"
#include "../../storage/repositories.h"
#include "../compare/comparison_service.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace ludoris::analysis::predict {

namespace {

constexpr const char* kHardwareKeys[] = {field::kGpu,        field::kGpuVram,    field::kFormFactor,
                                         field::kCpu,        field::kRamCapacity, field::kRamSpeed,
                                         field::kRamModules, field::kStorageClass, field::kStorageLink};

Error invalid(const std::string& message, const std::string& detail = {}) {
    return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, message, detail);
}

// Analyses every finished local run of the game that has no summaries yet, so none is silently ignored.
Status analyzeAll(storage::Store& store, const GameId& game) {
    std::vector<SessionId> pending;
    {
        auto g = store.lock();
        LUDORIS_TRY(rows, storage::sessions::forGame(g.db(), game));
        for (const auto& s : rows.value())
            if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local) pending.push_back(s.id);
    }
    for (const auto& id : pending) LUDORIS_CHECK(ensureAnalyzed(store, id));
    return Ok();
}

const RunDescriptor* findRun(const std::vector<RunDescriptor>& runs, const std::string& id) {
    for (const auto& r : runs)
        if (r.sessionId == id) return &r;
    return nullptr;
}

// The numeric parts of a result, for reproduction checks.
nlohmann::json numbers(const nlohmann::json& result) {
    const auto pick = [](const nlohmann::json& block) {
        if (!block.is_object()) return nlohmann::json(nullptr);
        nlohmann::json out = nlohmann::json::object();
        for (const char* k : {"low", "median", "high", "p10", "p90", "n"})
            if (block.contains(k)) out[k] = block[k];
        return out;
    };
    return {{"avgFps", pick(result.value("avgFps", nlohmann::json()))},
            {"onePercentLowFps", pick(result.value("onePercentLowFps", nlohmann::json()))}};
}

std::set<std::string> sourceKeys(const nlohmann::json& result) {
    std::set<std::string> out;
    for (const auto& s : result.value("sources", nlohmann::json::array()))
        out.insert(s.value("role", "") + " " + s.value("sessionId", ""));
    return out;
}

}  // namespace

Result<nlohmann::json> PredictionService::estimate(const nlohmann::json& config, const TestConditions& conditions,
                                                   std::optional<double> targetFps) {
    if (!config.is_object() || !config.contains("game") || !config["game"].is_string())
        return invalid("The configuration must be a JSON object naming the game (\"game\").");
    for (const auto& [key, v] : config.items())
        if (key != "game" && key != "baselineSession" && key != "method" && key != "hardware")
            return invalid("Unknown configuration key: " + key);
    const auto game = GameId::parse(config["game"].get<std::string>());
    if (!game) return invalid("\"game\" is not a valid game id.");
    LUDORIS_CHECK(validateConditions(conditions));

    EstimateRequest request;
    request.gameId = game->toString();
    request.targetFps = targetFps ? targetFps : conditions.targetFps;
    const std::string method = config.value("method", "auto");
    if (method == "observed") request.method = Method::Observed;
    else if (method == "paired_scaling") request.method = Method::PairedScaling;
    else if (method != "auto") return invalid("\"method\" must be auto, observed or paired_scaling.");

    LUDORIS_CHECK(analyzeAll(store_, *game));
    auto g = store_.lock();
    LUDORIS_TRY(row, storage::games::get(g.db(), *game));
    (void)row;
    LUDORIS_TRY(all, loadGameRuns(g.db(), *game));
    const auto& runs = all.value().runs;

    // Today's setup: the named baseline, else the newest local run.
    const RunDescriptor* base = nullptr;
    if (config.contains("baselineSession") && !config["baselineSession"].is_null()) {
        const std::string id = config["baselineSession"].get<std::string>();
        base = findRun(runs, id);
        if (!base) return makeError(ErrorCode::NotFound, Subsystem::Analysis, "The baseline session is not a finished run of this game.", id);
        request.baselineSessionId = id;
    } else {
        for (const auto& r : runs)
            if (!r.imported) base = &r;   // runs are oldest first
    }

    addConditionFields(request.target, conditions);
    const nlohmann::json hardware = config.value("hardware", nlohmann::json::object());
    if (!hardware.is_object()) return invalid("\"hardware\" must be an object.");
    const RunDescriptor* hardwareSource = base;
    if (hardware.contains("fromSession")) {
        const std::string id = hardware["fromSession"].get<std::string>();
        hardwareSource = findRun(runs, id);
        if (!hardwareSource) return makeError(ErrorCode::NotFound, Subsystem::Analysis, "hardware.fromSession is not a finished run of this game.", id);
    }
    if (hardwareSource)
        for (const char* k : kHardwareKeys)
            if (const auto it = hardwareSource->fields.find(k); it != hardwareSource->fields.end()) request.target[k] = it->second;
    // A different graphics card does not inherit today's memory size or form factor.
    if (hardware.contains(field::kGpu)) {
        request.target.erase(field::kGpuVram);
        request.target.erase(field::kFormFactor);
    }
    for (const auto& [key, v] : hardware.items()) {
        if (key == "fromSession") continue;
        if (std::find_if(std::begin(kHardwareKeys), std::end(kHardwareKeys), [&](const char* k) { return key == k; }) == std::end(kHardwareKeys))
            return invalid("Unknown hardware key: " + key);
        if (!v.is_string() || v.get<std::string>().empty() || v.get<std::string>().size() > 256)
            return invalid("hardware." + key + " must be a short text value.");
        request.target[key] = v.get<std::string>();
    }
    if (base)
        if (const auto it = base->fields.find(field::kCollector); it != base->fields.end()) request.target[field::kCollector] = it->second;
    {
        LUDORIS_TRY(build, storage::builds::latestForGame(g.db(), *game));
        std::optional<std::string> fingerprint;
        if (build.value()) fingerprint = buildFingerprint(build.value()->sha256);
        if (fingerprint) request.target[field::kBuild] = *fingerprint;
        else if (base)
            if (const auto it = base->fields.find(field::kBuild); it != base->fields.end()) request.target[field::kBuild] = it->second;
    }

    nlohmann::json result = computeEstimate(request, runs, config_);
    const std::string id = newId<EstimateTag>().toString();
    result["id"] = id;
    result["notAnalyzed"] = all.value().notAnalyzed;
    if (store_.readOnly()) return result;

    LUDORIS_TRY(tx, storage::Transaction::begin(g.db()));
    {
        nlohmann::json validation = nullptr;
        if (result["avgFps"].is_object() && result["avgFps"].contains("holdout")) validation = result["avgFps"]["holdout"];
        LUDORIS_TRY(st, g.db().prepare("INSERT INTO estimates(id, requested_config_json, conditions_json, algorithm_version, config_version, "
                                       "status, interval_type, estimate_json, sample_count, validation_json, reasons_json, created_utc) "
                                       "VALUES(?,?,?,?,?,?,?,?,?,?,?,?);"));
        const auto now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        st.value().bind(1, id).bind(2, config.dump()).bind(3, nlohmann::json(conditions).dump()).bind(4, std::string(kPredictVersion))
            .bind(5, std::string(kPredictConfigVersion)).bind(6, result["status"].get<std::string>())
            .bind(7, result["intervalType"].get<std::string>()).bind(8, result.dump())
            .bind(9, result["independentRuns"].get<std::int64_t>());
        if (validation.is_null()) st.value().bindNull(10);
        else st.value().bind(10, validation.dump());
        st.value().bind(11, result["reasons"].dump()).bind(12, static_cast<std::int64_t>(now));
        LUDORIS_CHECK(st.value().run());
    }
    for (const auto& s : result["sources"]) {
        LUDORIS_TRY(st, g.db().prepare("INSERT OR IGNORE INTO estimate_sources(estimate_id, session_id, role) VALUES(?,?,?);"));
        st.value().bind(1, id).bind(2, s["sessionId"].get<std::string>()).bind(3, s["role"].get<std::string>());
        LUDORIS_CHECK(st.value().run());
    }
    LUDORIS_CHECK(tx.value().commit());
    return result;
}

Result<nlohmann::json> PredictionService::get(const std::string& estimateId) {
    auto g = store_.lock();
    LUDORIS_TRY(st, g.db().prepare("SELECT estimate_json FROM estimates WHERE id = ?;"));
    st.value().bind(1, estimateId);
    LUDORIS_TRY(step, st.value().step());
    if (!step.value())
        return makeError(ErrorCode::NotFound, Subsystem::Analysis, "No stored estimate has that id.", estimateId);
    auto j = nlohmann::json::parse(st.value().text(0), nullptr, false);
    if (j.is_discarded()) return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The stored estimate cannot be read.");
    return j;
}

Result<nlohmann::json> PredictionService::reproduce(const std::string& estimateId) {
    LUDORIS_TRY(stored, get(estimateId));
    if (stored.value().value("methodVersion", "") != kPredictVersion ||
        stored.value()["config"] != predictConfigDocument(config_))
        return makeError(ErrorCode::ValidationFailed, Subsystem::Analysis,
                         "This estimate was computed by a different method version or configuration and cannot be reproduced.");
    LUDORIS_TRY(request, estimateRequestFrom(stored.value()["request"]));

    auto g = store_.lock();
    std::vector<std::string> ids;
    {
        LUDORIS_TRY(st, g.db().prepare("SELECT DISTINCT session_id FROM estimate_sources WHERE estimate_id = ? ORDER BY session_id;"));
        st.value().bind(1, estimateId);
        for (;;) {
            LUDORIS_TRY(step, st.value().step());
            if (!step.value()) break;
            ids.push_back(st.value().text(0));
        }
    }
    std::vector<RunDescriptor> runs;
    for (const auto& text : ids) {
        const auto id = SessionId::parse(text);
        if (!id) return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored estimate source is unreadable.");
        LUDORIS_TRY(run, loadRunDescriptor(g.db(), *id));
        runs.push_back(std::move(run.value()));
    }
    std::sort(runs.begin(), runs.end(), [](const RunDescriptor& a, const RunDescriptor& b) {
        return a.startUtc != b.startUtc ? a.startUtc < b.startUtc : a.sessionId < b.sessionId;
    });
    const auto again = computeEstimate(request.value(), runs, config_);

    std::vector<std::string> differences;
    if (numbers(again) != numbers(stored.value())) differences.push_back("numbers");
    const bool numeric = !stored.value()["avgFps"].is_null();
    if (numeric && again["status"] != stored.value()["status"]) differences.push_back("status");
    if (numeric && again["method"] != stored.value()["method"]) differences.push_back("method");
    if (numeric && sourceKeys(again) != sourceKeys(stored.value())) differences.push_back("sources");
    return nlohmann::json{{"id", estimateId},
                          {"reproduced", differences.empty()},
                          {"differences", differences},
                          {"sourceRuns", ids.size()},
                          {"stored", numbers(stored.value())},
                          {"recomputed", numbers(again)}};
}

}  // namespace ludoris::analysis::predict
