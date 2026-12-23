#include "run_descriptor.h"

#include "../../storage/repositories.h"
#include "../analysis_version.h"

#include <algorithm>

namespace ludoris::analysis {

namespace {

std::optional<double> numberAt(const nlohmann::json& j, const char* key) {
    if (!j.is_object() || !j.contains(key)) return std::nullopt;
    const auto& v = j[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_object() && v.contains("value") && v["value"].is_number()) return v["value"].get<double>();
    return std::nullopt;
}

RunMetrics metricsFrom(const nlohmann::json& stored) {
    RunMetrics m;
    m.avgFps = numberAt(stored, "avgFps");
    m.onePercentLowFps = numberAt(stored, "onePercentLowFps");
    const nlohmann::json full = stored.value("full", nlohmann::json::object());
    // Keys as FrameMetrics is serialized.
    m.p50Ms = numberAt(full, "p50_ms");
    m.p95Ms = numberAt(full, "p95_ms");
    m.p99Ms = numberAt(full, "p99_ms");
    m.p999Ms = numberAt(full, "p999_ms");
    m.coverage = numberAt(full, "coverage");
    m.activeSeconds = numberAt(full, "active_seconds");
    const nlohmann::json counts = full.value("counts", nlohmann::json::object());
    m.eligibleFrames = counts.value("eligible", std::int64_t{0});
    // Imported records carry only the hitch totals, not the events.
    if (stored.contains("hitchSummary")) {
        m.hitchCount = numberAt(stored["hitchSummary"], "count");
        m.hitchExcessMs = numberAt(stored["hitchSummary"], "excessMs");
    }
    const nlohmann::json hitches = stored.value("hitches", nlohmann::json::object());
    if (hitches.is_object() && hitches.contains("events") && hitches["events"].is_array()) {
        double excess = 0;
        for (const auto& e : hitches["events"]) excess += e.value("excess_ms", 0.0);
        m.hitchCount = static_cast<double>(hitches["events"].size());
        m.hitchExcessMs = excess;
    }
    return m;
}

}  // namespace

void to_json(nlohmann::json& j, const RunMetrics& m) {
    const auto v = [](const std::optional<double>& x) { return x ? nlohmann::json(*x) : nlohmann::json(nullptr); };
    j = {{"avgFps", v(m.avgFps)},     {"onePercentLowFps", v(m.onePercentLowFps)}, {"p50Ms", v(m.p50Ms)},
         {"p95Ms", v(m.p95Ms)},       {"p99Ms", v(m.p99Ms)},                       {"p999Ms", v(m.p999Ms)},
         {"hitchCount", v(m.hitchCount)}, {"hitchExcessMs", v(m.hitchExcessMs)},   {"coverage", v(m.coverage)},
         {"activeSeconds", v(m.activeSeconds)}, {"eligibleFrames", m.eligibleFrames}};
}

Result<RunDescriptor> loadRunDescriptor(storage::Connection& db, const SessionId& id) {
    LUDORIS_TRY(row, storage::sessions::get(db, id));
    const auto& s = row.value();
    if (s.state != CaptureState::Completed)
        return makeError(ErrorCode::InvalidState, Subsystem::Analysis, "Only finished sessions can be compared.",
                         "session " + id.toString() + " is " + std::string(toString(s.state)));
    RunDescriptor out;
    out.sessionId = id.toString();
    out.gameId = s.gameId.toString();
    out.imported = s.origin == SessionOrigin::Imported;
    out.startUtc = s.startUtc ? s.startUtc->value : 0;
    out.completeness = s.completeness;
    if (s.framesLost && s.framesReceived && *s.framesReceived + *s.framesLost > 0)
        out.lossShare = static_cast<double>(*s.framesLost) / static_cast<double>(*s.framesReceived + *s.framesLost);

    TestConditions conditions;
    if (!s.conditions.empty()) {
        try {
            from_json(s.conditions, conditions);
        } catch (const std::exception& e) {
            return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The stored test conditions cannot be read.", e.what());
        }
    }
    addConditionFields(out.fields, conditions);
    addCollectorField(out.fields, s.kind, s.captureProfile, s.providerVersions);

    if (s.snapshotId) {
        LUDORIS_TRY(snapshot, storage::snapshots::get(db, *s.snapshotId));
        const std::string adapter = s.adapterKey.value_or("");
        addHardwareFields(out.fields, snapshot.value(), adapter);
        for (const auto& g : snapshot.value().gpus)
            if (g.adapterKey == adapter) out.labels["gpu_name"] = g.name;
        if (!snapshot.value().cpu.brand.empty()) out.labels["cpu_name"] = snapshot.value().cpu.brand;
    }
    // An imported record carries its fields verbatim: its collector and build cannot be re-derived here.
    if (out.imported && s.captureProfile.is_object() && s.captureProfile.contains("fields")) {
        for (const auto& [name, v] : s.captureProfile["fields"].items())
            if (v.is_string()) out.fields[name] = v.get<std::string>();
    } else if (s.buildId) {
        LUDORIS_TRY(builds, storage::builds::forGame(db, s.gameId));
        for (const auto& b : builds.value()) {
            if (b.id != *s.buildId) continue;
            if (const auto f = buildFingerprint(b.sha256)) out.fields[field::kBuild] = *f;
        }
    }

    // Summaries of another metrics version are not comparable and count as not analysed.
    LUDORIS_TRY(st, db.prepare("SELECT domain, metrics_json FROM summaries WHERE session_id = ? AND selector = ? AND algorithm_version = ? ORDER BY domain, id;"));
    st.value().bind(1, id.toString()).bind(2, std::string(storage::kWholeSessionSelector)).bind(3, std::string(kMetricsVersion));
    for (;;) {
        LUDORIS_TRY(step, st.value().step());
        if (!step.value()) break;
        const auto domain = parseEnum<FrameDomain>(st.value().text(0));
        const auto metrics = nlohmann::json::parse(st.value().text(1), nullptr, false);
        if (!domain || metrics.is_discarded())
            return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored summary cannot be read.");
        out.metrics.emplace(*domain, metricsFrom(metrics));
    }
    if (out.metrics.empty())
        return makeError(ErrorCode::InvalidState, Subsystem::Analysis, "That session has not been analysed yet.",
                         id.toString(), false, "Run `sessions analyze` on it first.");
    return out;
}

Result<GameRuns> loadGameRuns(storage::Connection& db, const GameId& game) {
    LUDORIS_TRY(rows, storage::sessions::forGame(db, game));
    GameRuns out;
    for (const auto& s : rows.value()) {
        if (s.state != CaptureState::Completed) continue;
        auto run = loadRunDescriptor(db, s.id);
        if (run) out.runs.push_back(std::move(run.value()));
        else if (run.error().code == ErrorCode::InvalidState) out.notAnalyzed.push_back(s.id.toString());
        else return run.error();
    }
    std::sort(out.runs.begin(), out.runs.end(), [](const RunDescriptor& a, const RunDescriptor& b) {
        return a.startUtc != b.startUtc ? a.startUtc < b.startUtc : a.sessionId < b.sessionId;
    });
    return out;
}

std::optional<FrameDomain> commonDomain(const std::vector<const RunDescriptor*>& runs) {
    for (const auto d : {FrameDomain::AppFrame, FrameDomain::AppPresent, FrameDomain::Displayed}) {
        if (!runs.empty() && std::all_of(runs.begin(), runs.end(), [&](const RunDescriptor* r) { return r->metrics.count(d) > 0; }))
            return d;
    }
    return std::nullopt;
}

}  // namespace ludoris::analysis
