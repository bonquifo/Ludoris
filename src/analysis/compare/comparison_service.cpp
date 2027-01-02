#include "comparison_service.h"

#include "../../platform/sha256.h"
#include "../../storage/repositories.h"
#include "../analysis_version.h"
#include "../model/performance_model.h"
#include "../services/diagnostic_service.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>

namespace ludoris::analysis {

namespace {

// Field names as a reader would say them ("render_scale" -> "render scale").
std::string words(std::string names) {
    std::replace(names.begin(), names.end(), '_', ' ');
    return names;
}

std::string join(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& i : items) out += (out.empty() ? "" : ", ") + i;
    return out;
}

nlohmann::json optional(const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); }

nlohmann::json delta(const char* metric, const std::optional<double>& a, const std::optional<double>& b) {
    nlohmann::json d = {{"metric", metric}, {"baseline", optional(a)}, {"candidate", optional(b)},
                        {"absolute", nullptr},  {"percent", nullptr},  {"note", ""}};
    if (!a || !b) {
        d["note"] = "not available in one of the runs";
        return d;
    }
    d["absolute"] = *b - *a;
    if (*a == 0.0) d["note"] = "no percentage: the baseline value is zero";
    else d["percent"] = 100.0 * (*b - *a) / *a;
    return d;
}

std::optional<double> perMinute(const RunMetrics& m) {
    if (!m.hitchCount || !m.activeSeconds || *m.activeSeconds <= 0) return std::nullopt;
    return *m.hitchCount * 60.0 / *m.activeSeconds;
}

// A lower render load than the baseline: smaller render scale or fewer pixels, with nothing else changed.
bool lowersRenderLoad(const FieldDiff& d) {
    if (!d.baseline || !d.candidate) return false;
    try {
        if (d.field == field::kRenderScale) return std::stod(*d.candidate) < std::stod(*d.baseline);
        if (d.field == field::kResolution) {
            const auto pixels = [](const std::string& s) { return std::stod(s) * std::stod(s.substr(s.find('x') + 1)); };
            return pixels(*d.candidate) < pixels(*d.baseline);
        }
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

// What one lower-render-load retest says about the baseline's D01 (GPU limit) or D02 (CPU side).
nlohmann::json assessRetest(const nlohmann::json& findings, const std::optional<double>& baselineFps,
                            const std::optional<double>& candidateFps) {
    nlohmann::json out = nlohmann::json::array();
    if (!baselineFps || !candidateFps || *baselineFps <= 0) return out;
    const double gain = (*candidateFps - *baselineFps) / *baselineFps;
    for (const auto& f : findings) {
        const std::string rule = f.value("ruleId", "");
        if (f.value("state", "") != "triggered" || (rule != "D01" && rule != "D02")) continue;
        const bool gpu = rule == "D01";
        const bool responded = gain >= kRetestResponseGain, flat = gain <= kRetestFlatGain;
        std::string verdict = "inconclusive";
        if ((gpu && responded) || (!gpu && flat)) verdict = "supports";
        else if ((gpu && flat) || (!gpu && responded)) verdict = "contradicts";
        out.push_back({{"ruleId", rule},
                       {"classification", f.value("classification", "")},
                       {"verdict", verdict},
                       {"confidence", verdict == "supports" ? "likely" : "inconclusive"},
                       {"gainPercent", gain * 100.0},
                       {"basis", "one retest with lower render load; respond threshold 10 %, flat threshold 3 %"}});
    }
    return out;
}

Result<nlohmann::json> storedFindings(storage::Connection& db, const SessionId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT explanation_json FROM findings WHERE session_id = ? ORDER BY rule_id;"));
    st.value().bind(1, id.toString());
    nlohmann::json out = nlohmann::json::array();
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        auto j = nlohmann::json::parse(st.value().text(0), nullptr, false);
        if (!j.is_discarded()) out.push_back(std::move(j));
    }
    return out;
}

}  // namespace

Status ensureAnalyzed(storage::Store& store, const SessionId& session, storage::Store* readFrom) {
    static std::mutex oneAtATime;
    const std::lock_guard analysing(oneAtATime);
    {
        auto g = store.lock();
        LUDORIS_TRY(row, storage::sessions::get(g.db(), session));
        if (row.value().origin == SessionOrigin::Imported) return Ok();
        // Analysed with these versions already? Findings of older rules are made again while the frames are still there.
        LUDORIS_TRY(st, g.db().prepare("SELECT EXISTS(SELECT 1 FROM summaries WHERE session_id = ?1 AND algorithm_version = ?2), "
                                       "EXISTS(SELECT 1 FROM findings WHERE session_id = ?1 AND rule_version = ?3), "
                                       "EXISTS(SELECT 1 FROM frame_intervals WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?1)), "
                                       "EXISTS(SELECT 1 FROM summaries WHERE session_id = ?1 AND selector = ?4 AND algorithm_version = ?5);"));
        st.value().bind(1, session.toString()).bind(2, std::string(kMetricsVersion)).bind(3, std::string(kRulesVersion))
            .bind(4, std::string(kModelSelector)).bind(5, std::string(kModelVersion));
        LUDORIS_TRY(step, st.value().step());
        // The performance model is made from the frames too, so a recording that still has them gets one.
        if (step.value() && st.value().i64(0) != 0 && ((st.value().i64(1) != 0 && st.value().i64(3) != 0) || st.value().i64(2) == 0))
            return Ok();
    }
    if (store.readOnly()) return Ok();
    LUDORIS_TRY(done, DiagnosticService(store).analyze(session, readFrom));
    (void)done;
    return Ok();
}

Result<nlohmann::json> compareRuns(const RunDescriptor& a, const RunDescriptor& b, const nlohmann::json& baselineFindings) {
    const auto domain = commonDomain({&a, &b});
    if (!domain)
        return makeError(ErrorCode::ValidationFailed, Subsystem::Analysis, "The two runs have no frame-timing domain in common.");
    const RunMetrics& ma = a.metrics.at(*domain);
    const RunMetrics& mb = b.metrics.at(*domain);
    const auto matrix = compareFields(a.fields, b.fields);
    const auto differing = differingFields(matrix);
    const auto unknown = unknownRequiredFields(matrix);

    nlohmann::json deltas = nlohmann::json::array({
        delta("avg_fps", ma.avgFps, mb.avgFps),
        delta("one_percent_low_fps", ma.onePercentLowFps, mb.onePercentLowFps),
        delta("p50_ms", ma.p50Ms, mb.p50Ms),
        delta("p95_ms", ma.p95Ms, mb.p95Ms),
        delta("p99_ms", ma.p99Ms, mb.p99Ms),
        delta("p999_ms", ma.p999Ms, mb.p999Ms),
        delta("hitch_count", ma.hitchCount, mb.hitchCount),
        delta("hitch_excess_ms", ma.hitchExcessMs, mb.hitchExcessMs),
        delta("hitches_per_minute", perMinute(ma), perMinute(mb)),
        delta("coverage", ma.coverage, mb.coverage),
        delta("active_seconds", ma.activeSeconds, mb.activeSeconds),
        delta("eligible_frames", static_cast<double>(ma.eligibleFrames), static_cast<double>(mb.eligibleFrames)),
    });

    std::vector<std::string> caveats;
    if (!unknown.empty()) caveats.push_back("Not recorded in one or both runs: " + join(unknown) + ". The runs may not be comparable.");
    if (differing.empty() && unknown.empty())
        caveats.push_back("Same recorded configuration: the differences show run-to-run variation.");
    else if (differing.size() == 1 && unknown.empty())
        caveats.push_back("One thing changed (" + words(differing.front()) +
                          "). The difference is consistent with that change; a single pair of runs does not prove it.");
    else if (differing.size() > 1)
        caveats.push_back("Several things differ (" + words(join(differing)) + "), so no cause can be attributed.");
    if (std::any_of(matrix.begin(), matrix.end(), [](const FieldDiff& d) { return d.result == FieldMatch::Confounder; }))
        caveats.push_back("The graphics driver or Windows build differs; that may explain part of the difference.");
    if (ma.activeSeconds && mb.activeSeconds) {
        const double lo = std::min(*ma.activeSeconds, *mb.activeSeconds), hi = std::max(*ma.activeSeconds, *mb.activeSeconds);
        if (hi > 0 && lo / hi < 0.75) caveats.push_back("The two recordings are of quite different length.");
    }
    if ((ma.coverage && *ma.coverage < 0.9) || (mb.coverage && *mb.coverage < 0.9))
        caveats.push_back("One of the runs has gaps (coverage below 90 %).");
    if (a.imported || b.imported) caveats.push_back("An imported record is included; it was not measured on this PC and is unverified.");
    caveats.push_back("Game settings are as entered by the player or as read from the game's and driver's settings when the "
                      "recording began; they were not checked while it ran.");

    const bool oneChange = differing.size() == 1 && unknown.empty();
    nlohmann::json retest = nlohmann::json::array();
    if (oneChange) {
        for (const auto& d : matrix)
            if (d.result == FieldMatch::Differs && lowersRenderLoad(d)) retest = assessRetest(baselineFindings, ma.avgFps, mb.avgFps);
    }

    return nlohmann::json{{"schema", kComparisonSchema},
                          {"comparisonVersion", kComparisonVersion},
                          {"baselineSession", a.sessionId},
                          {"candidateSession", b.sessionId},
                          {"domain", toString(*domain)},
                          {"percentileConvention", kPercentileConvention},
                          {"deltas", deltas},
                          {"matrix", matrix},
                          {"changedConditions", differing},
                          {"unknownConditions", unknown},
                          {"conditionsComparable", sameConfiguration(matrix)},
                          {"oneChange", oneChange ? nlohmann::json(differing.front()) : nlohmann::json(nullptr)},
                          {"retestAssessment", retest},
                          {"caveats", caveats}};
}

Result<nlohmann::json> ComparisonService::compare(const SessionId& baseline, const SessionId& candidate) {
    if (baseline == candidate)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "Choose two different sessions to compare.");
    LUDORIS_CHECK(ensureAnalyzed(store_, baseline));
    LUDORIS_CHECK(ensureAnalyzed(store_, candidate));
    auto g = store_.lock();
    LUDORIS_TRY(a, loadRunDescriptor(g.db(), baseline));
    LUDORIS_TRY(b, loadRunDescriptor(g.db(), candidate));
    if (a.value().gameId != b.value().gameId)
        return makeError(ErrorCode::ValidationFailed, Subsystem::Analysis, "Only sessions of the same game can be compared.");
    LUDORIS_TRY(findings, storedFindings(g.db(), baseline));
    LUDORIS_TRY(result, compareRuns(a.value(), b.value(), findings.value()));

    LUDORIS_TRY(hex, sha256Hex("comparison|" + baseline.toString() + "|" + candidate.toString() + "|" + kComparisonVersion));
    std::array<std::uint8_t, 16> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::uint8_t>(std::stoul(hex.value().substr(2 * i, 2), nullptr, 16));
    const std::string id = Uuid::fromRandomBytes(bytes).toString();
    nlohmann::json out = result.value();
    out["id"] = id;
    if (!store_.readOnly()) {
        LUDORIS_TRY(tx, storage::Transaction::begin(g.db()));
        {
            LUDORIS_TRY(st, g.db().prepare("DELETE FROM comparison_runs WHERE id = ?;"));
            st.value().bind(1, id);
            LUDORIS_CHECK(st.value().run());
        }
        LUDORIS_TRY(st, g.db().prepare("INSERT INTO comparison_runs(id, baseline_session_id, target_session_id, comparison_version, "
                                       "differences_json, result_json, created_utc) VALUES(?,?,?,?,?,?,?);"));
        const auto now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        st.value().bind(1, id).bind(2, baseline.toString()).bind(3, candidate.toString()).bind(4, std::string(kComparisonVersion))
            .bind(5, out["matrix"].dump()).bind(6, out.dump()).bind(7, static_cast<std::int64_t>(now));
        LUDORIS_CHECK(st.value().run());
        LUDORIS_CHECK(tx.value().commit());
    }
    return out;
}

Result<nlohmann::json> ComparisonService::listEligibleReferences(const SessionId& target) {
    LUDORIS_CHECK(ensureAnalyzed(store_, target));
    auto g = store_.lock();
    LUDORIS_TRY(t, loadRunDescriptor(g.db(), target));
    const auto gameId = GameId::parse(t.value().gameId);
    if (!gameId) return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The session has no readable game.");
    LUDORIS_TRY(all, loadGameRuns(g.db(), *gameId));
    nlohmann::json items = nlohmann::json::array();
    for (const auto& r : all.value().runs) {
        if (r.sessionId == t.value().sessionId || !commonDomain({&t.value(), &r})) continue;
        const auto matrix = compareFields(t.value().fields, r.fields);
        const auto differing = differingFields(matrix);
        const auto unknown = unknownRequiredFields(matrix);
        if (!unknown.empty() || differing.size() > 1) continue;
        items.push_back({{"sessionId", r.sessionId},
                         {"match", differing.empty() ? "same_configuration" : "one_change"},
                         {"change", differing.empty() ? nlohmann::json(nullptr) : nlohmann::json(differing.front())},
                         {"origin", r.imported ? "imported" : "local"},
                         {"startUtc", r.startUtc}});
    }
    return nlohmann::json{{"target", t.value().sessionId}, {"items", items}, {"notAnalyzed", all.value().notAnalyzed}};
}

Result<nlohmann::json> ComparisonService::retestPlan(const SessionId& session) {
    LUDORIS_CHECK(ensureAnalyzed(store_, session));
    auto g = store_.lock();
    LUDORIS_TRY(run, loadRunDescriptor(g.db(), session));
    LUDORIS_TRY(findings, storedFindings(g.db(), session));
    nlohmann::json keep = nlohmann::json::object();
    nlohmann::json state = nlohmann::json::array();
    for (const auto& name : allFields()) {
        if (fieldKind(name) == FieldKind::Confounder) continue;
        const auto it = run.value().fields.find(name);
        if (it != run.value().fields.end()) keep[name] = it->second;
        else if (fieldRequired(name)) state.push_back(name);
    }
    nlohmann::json retests = nlohmann::json::array();
    for (const auto& f : findings.value())
        if (f.value("state", "") == "triggered" && !f.value("retest", "").empty())
            retests.push_back({{"ruleId", f["ruleId"]}, {"findingId", f["id"]}, {"change", f["retest"]}});
    nlohmann::json steps = nlohmann::json::array();
    if (!state.empty()) steps.push_back("State the settings listed in stateBeforeRetesting when recording (--conditions).");
    steps.push_back("Change one thing only, keep everything in keepTheSame, and follow the same route.");
    steps.push_back("Record at least one new run, then compare it with this one (`compare --baseline ... --candidate ...`).");
    return nlohmann::json{{"sessionId", session.toString()}, {"keepTheSame", keep}, {"stateBeforeRetesting", state},
                          {"retests", retests}, {"steps", steps}};
}

}  // namespace ludoris::analysis
