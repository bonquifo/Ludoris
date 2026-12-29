#include "experiments.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/compare/fields.h"
#include "../analysis/observations.h"
#include "../inspection/settings/settings_snapshot.h"
#include "../platform/uuid_gen.h"
#include "../storage/repositories.h"
#include "format.h"
#include "library.h"
#include "settings_capture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>

namespace ludoris::application {

namespace st = inspection::settings;
namespace field = analysis::field;

namespace {

constexpr double kMinimumNoise = 0.03;
constexpr double kClearRise = 0.10;

std::int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string percent(double share) { return number(std::optional<double>(100 * std::fabs(share)), 0) + " %"; }

std::string titleOf(const storage::SessionRow& s) {
    const Now now = systemNow();
    return day(s.startUtc.value_or(s.createdUtc), now.utc, now.offsetMinutes) + kDot + duration(s.activeDurationNs);
}

std::string titleFor(storage::Connection& db, const SessionId& id) {
    const auto row = storage::sessions::get(db, id);
    return row ? titleOf(row.value()) : std::string(kDash);
}

ExperimentView viewOf(storage::Connection& db, const storage::ExperimentRow& e) {
    ExperimentView v;
    v.id = e.id;
    v.templateId = e.question;
    if (const auto* t = experimentTemplate(e.question)) {
        v.question = t->question;
        v.change = t->change;
        v.keepSame = t->keepSame;
    }
    v.baselineTitle = titleFor(db, e.baseline);
    if (e.candidate) v.candidateTitle = titleFor(db, *e.candidate);
    if (e.verdict.is_object()) {
        v.done = true;
        v.summary = e.verdict.value("summary", std::string());
        v.notes = e.verdict.value("notes", std::vector<std::string>());
    }
    return v;
}

std::string fieldWords(std::string name) {
    std::replace(name.begin(), name.end(), '_', ' ');
    return name;
}

struct Comparison {
    nlohmann::json result;
    std::vector<std::string> refusals;     // what else changed
    std::vector<std::string> notes;
    bool changeSeen = false;
};

// The settings keys that differ and what each means, from the two recordings' snapshots.
Status checkSettings(storage::Connection& db, const SessionId& a, const SessionId& b, const ExperimentTemplate& t,
                     Comparison& out) {
    LUDORIS_TRY(first, storage::facts::forSession(db, a));
    LUDORIS_TRY(second, storage::facts::forSession(db, b));
    const auto before = snapshotFromFacts(first.value());
    const auto after = snapshotFromFacts(second.value());
    if (!before || !after) {
        out.notes.push_back("One of the recordings has no settings record, so other setting changes cannot be ruled out.");
        return Ok();
    }
    std::map<std::string, std::string> meaning;   // "source/key" -> meaning
    for (const auto* snapshot : {&*before, &*after}) {
        for (const auto& file : snapshot->games)
            for (const auto& item : file.items) meaning["game settings/" + item.key] = std::string(toString(item.meaning));
        if (snapshot->nvidia)
            for (const auto& n : snapshot->nvidia->settings)
                meaning["NVIDIA profile/" + n.name] = n.name == "max_frame_rate"  ? "frame_cap"
                                                      : n.name == "vertical_sync" ? "vsync"
                                                                                  : n.name;
    }
    for (const auto& c : st::settingsChanges(*before, *after)) {
        const auto it = meaning.find(c.source + "/" + c.key);
        const std::string what = it == meaning.end() ? c.key : it->second;
        if (std::find(t.allowedSettings.begin(), t.allowedSettings.end(), what) != t.allowedSettings.end()) out.changeSeen = true;
        else out.refusals.push_back("The setting " + c.key + " (" + c.source + ") changed too.");
    }
    return Ok();
}

Status checkDisplay(storage::Connection& db, const SessionId& a, const SessionId& b, const ExperimentTemplate& t, Comparison& out) {
    LUDORIS_TRY(first, analysis::loadObservations(db, a, std::nullopt));
    LUDORIS_TRY(second, analysis::loadObservations(db, b, std::nullopt));
    if (first.value().displays.empty() || second.value().displays.empty()) return Ok();
    const auto& x = first.value().displays.back();
    const auto& y = second.value().displays.back();
    const bool refreshChanged = std::fabs(x.refreshHz - y.refreshHz) > 1;
    if (t.id == "display_cap") {
        if (refreshChanged) out.changeSeen = true;
        return Ok();
    }
    if (x.width != y.width || x.height != y.height || refreshChanged)
        out.refusals.push_back("The screen mode differed between the two recordings.");
    return Ok();
}

std::optional<double> delta(const nlohmann::json& result, const char* metric, const char* key) {
    for (const auto& d : result.value("deltas", nlohmann::json::array()))
        if (d.value("metric", std::string()) == metric && d.contains(key) && d[key].is_number()) return d[key].get<double>();
    return std::nullopt;
}

// How far identical runs of this game differ by themselves: the spread of average frame rate among recordings that were
// made with the same recorded configuration as the first one.
Result<double> noiseFloor(storage::Store& store, const GameId& game, const SessionId& baseline) {
    analysis::ComparisonService comparisons(store);
    LUDORIS_TRY(eligible, comparisons.listEligibleReferences(baseline));
    double noise = kMinimumNoise;
    for (const auto& item : eligible.value().value("items", nlohmann::json::array())) {
        if (item.value("match", std::string()) != "same_configuration" || item.value("origin", std::string()) != "local") continue;
        const auto other = SessionId::parse(item.value("sessionId", std::string()));
        if (!other) continue;
        const auto result = comparisons.compare(baseline, *other);
        if (!result) continue;
        if (const auto p = delta(result.value(), "avg_fps", "percent")) noise = std::max(noise, std::fabs(*p) / 100);
    }
    (void)game;
    return noise;
}

struct Verdict {
    bool clear = false;
    bool supports = false;
    std::string summary;
};

Verdict judge(const ExperimentTemplate& t, const nlohmann::json& result, double noise) {
    const char* metric = t.measure == ExperimentMeasure::LowRate   ? "one_percent_low_fps"
                         : t.measure == ExperimentMeasure::Hitches ? "hitches_per_minute"
                                                                   : "avg_fps";
    const std::string name = t.measure == ExperimentMeasure::LowRate   ? "the 1 % low frame rate"
                             : t.measure == ExperimentMeasure::Hitches ? "hitches per minute"
                                                                       : "the average frame rate";
    const auto before = delta(result, metric, "baseline");
    const auto after = delta(result, metric, "candidate");
    Verdict v;
    if (!before || !after) {
        v.summary = "The recordings do not both have " + name + ", so no conclusion is drawn.";
        return v;
    }
    if (t.measure == ExperimentMeasure::Hitches) {
        // Counts are small and noisy: a change is only clear when it is at least half and at least one a minute.
        if (*before - *after >= std::max(1.0, *before / 2)) {
            v.clear = v.supports = true;
            v.summary = "Hitches per minute fell from " + number(before, 1) + " to " + number(after, 1) + ".";
        } else if (std::fabs(*before - *after) < 0.5) {
            v.clear = true;
            v.summary = "Hitches stayed about the same (" + number(before, 1) + " and " + number(after, 1) + " per minute).";
        } else {
            v.summary = "Hitches changed from " + number(before, 1) + " to " + number(after, 1) +
                        " per minute, which is not enough to tell.";
        }
        return v;
    }
    if (*before <= 0) {
        v.summary = "The first recording has no usable frame rate.";
        return v;
    }
    const double change = (*after - *before) / *before;
    const std::string rose = name + (change >= 0 ? " rose by " : " fell by ") + percent(change) + " (" + number(before, 1) + " to " +
                             number(after, 1) + ").";
    std::string out = rose;
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    if (std::fabs(change) <= noise) {
        v.clear = true;
        v.summary = "No clear change: " + rose + " Runs like these differ by up to " + percent(noise) + " by themselves.";
    } else if (change >= std::max(kClearRise, noise) || (t.id == "display_cap")) {
        v.clear = v.supports = true;
        v.summary = out;
    } else {
        v.summary = out + " The change is too small to tell.";
    }
    return v;
}

std::string conclusion(const std::string& id, const Verdict& v) {
    if (!v.clear) return {};
    const std::map<std::string, std::pair<const char*, const char*>> words = {
        {"gpu_limit", {"The graphics card seems to set the frame rate here.", "The graphics card does not seem to be the limit here."}},
        {"cpu_limit", {"The processor side seems to set the frame rate here.", "The processor side does not seem to be the limit here."}},
        {"vram", {"Graphics memory seems to have been tight.", "Graphics memory does not seem to have been tight."}},
        {"loading", {"The hitches seem to come from loading.", "The hitches do not seem to come from loading."}},
        {"shader", {"The hitches seem to come from compiling shaders.", "The hitches do not seem to come from compiling shaders."}},
        {"memory_growth", {"Memory seems to keep growing.", "Memory does not seem to keep growing."}},
        {"display_cap", {"The screen or a cap seems to set the frame rate.", "The screen or cap does not seem to set the frame rate."}},
        {"interference", {"The closed program seems to have interfered.", "The closed program does not seem to have mattered."}}};
    const auto it = words.find(id);
    if (it == words.end()) return {};
    return v.supports ? it->second.first : it->second.second;
}

// Memory growth is answered by one recording of the same replay played several times.
Result<Verdict> judgeMemory(storage::Store& store, const SessionId& session) {
    LUDORIS_CHECK(analysis::ensureAnalyzed(store, session));
    auto guard = store.lock();
    LUDORIS_TRY(stmt, guard.db().prepare("SELECT classification FROM findings WHERE session_id = ? AND rule_id = 'D09';"));
    stmt.value().bind(1, session.toString());
    LUDORIS_TRY(row, stmt.value().step());
    Verdict v;
    if (!row.value()) {
        v.summary = "This recording has no memory finding.";
        return v;
    }
    const std::string classification = stmt.value().text(0);
    if (classification == "not_evaluable") {
        v.summary = "The recording is too short or lacks memory readings, so no conclusion is drawn.";
        return v;
    }
    v.clear = true;
    v.supports = classification == "memory_growth";
    v.summary = v.supports ? "Private memory kept rising through the recording." : "Private memory did not keep rising.";
    return v;
}

Result<storage::ExperimentRow> loadRow(storage::Store& store, const std::string& id) {
    auto guard = store.lock();
    LUDORIS_TRY(row, storage::experiments::get(guard.db(), id));
    if (!row.value()) return makeError(ErrorCode::NotFound, Subsystem::Application, "No experiment has that id.");
    return *row.value();
}

}  // namespace

const std::vector<ExperimentTemplate>& experimentTemplates() {
    using M = ExperimentMeasure;
    static const std::vector<ExperimentTemplate> all = {
        {"gpu_limit", "Is the graphics card the limit?", "Lower the render resolution or render scale.",
         "Everything else, and the same scene or replay.", M::AverageRate,
         {field::kResolution, field::kRenderScale, field::kUpscaler}, {"width", "height", "render_scale", "upscaler"}, true},
        {"cpu_limit", "Is the processor side the limit?",
         "Play a quieter scene, or lower a crowd or simulation setting if the game has one.", "Resolution and graphics settings.",
         M::AverageRate, {field::kRoute, field::kQualityPreset}, {"quality_preset", "quality_group"}},
        {"vram", "Is graphics memory tight?", "Lower texture quality.", "Resolution and the scene.", M::LowRate,
         {field::kQualityPreset}, {"quality_preset", "quality_group"}, true},
        {"loading", "Are the hitches from loading?", "Play the same route a second time straight away.", "Everything.",
         M::Hitches},
        {"shader", "Are the hitches from shader compilation?",
         "Record the first run after a game or driver update, then a second run.", "Everything.", M::Hitches, {field::kBuild}},
        {"memory_growth", "Does memory keep growing?", "Play the same replay three times in one recording.", "Everything.",
         M::MemoryGrowth, {}, {}, false, true},
        {"display_cap", "Is the screen or a cap the limit?", "Change the refresh rate, VSync or the frame cap.",
         "Everything else.", M::AverageRate, {field::kVsync, field::kFrameCap},
         {"vsync", "frame_cap", "background_cap", "refresh_rate"}, true},
        {"interference", "Does another program interfere?", "Close one overlay or capture program of your choice.",
         "Everything.", M::LowRate, {field::kCollector}},
    };
    return all;
}

const ExperimentTemplate* experimentTemplate(const std::string& id) {
    for (const auto& t : experimentTemplates())
        if (t.id == id) return &t;
    return nullptr;
}

Result<std::vector<SessionChoice>> experimentSessions(storage::Store& store, const GameId& game) {
    auto guard = store.lock();
    LUDORIS_TRY(sessions, storage::sessions::forGame(guard.db(), game));
    auto rows = std::move(sessions.value());
    std::sort(rows.begin(), rows.end(),
              [](const storage::SessionRow& a, const storage::SessionRow& b) { return a.createdUtc.value > b.createdUtc.value; });
    std::vector<SessionChoice> out;
    for (const auto& s : rows)
        if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local) out.push_back({s.id, titleOf(s)});
    return out;
}

Result<std::vector<ExperimentView>> experimentsFor(storage::Store& store, const GameId& game) {
    auto guard = store.lock();
    LUDORIS_TRY(rows, storage::experiments::forGame(guard.db(), game));
    std::vector<ExperimentView> out;
    for (auto it = rows.value().rbegin(); it != rows.value().rend(); ++it) out.push_back(viewOf(guard.db(), *it));
    return out;
}

Result<std::string> startExperiment(storage::Store& store, const GameId& game, const std::string& templateId,
                                    const SessionId& baseline) {
    if (!experimentTemplate(templateId))
        return makeError(ErrorCode::InvalidArgument, Subsystem::Application, "There is no experiment of that kind.");
    auto guard = store.lock();
    LUDORIS_TRY(session, storage::sessions::get(guard.db(), baseline));
    if (session.value().gameId != game || session.value().state != CaptureState::Completed ||
        session.value().origin != SessionOrigin::Local)
        return makeError(ErrorCode::ValidationFailed, Subsystem::Application,
                         "Choose a finished recording of this game made on this PC.");
    storage::ExperimentRow e;
    e.id = newUuid().toString();
    e.gameId = game;
    e.question = templateId;
    e.baseline = baseline;
    e.createdUtc = UtcMicros{nowMicros()};
    LUDORIS_CHECK(storage::experiments::insert(guard.db(), e));
    return e.id;
}

Result<ExperimentView> finishExperiment(storage::Store& store, const std::string& experimentId, const SessionId& candidate) {
    LUDORIS_TRY(row, loadRow(store, experimentId));
    const auto* t = experimentTemplate(row.value().question);
    if (!t) return makeError(ErrorCode::IntegrityError, Subsystem::Application, "The stored experiment has an unknown kind.");
    const SessionId second = t->oneRecording ? row.value().baseline : candidate;
    std::vector<std::string> notes;
    Verdict verdict;
    if (t->oneRecording) {
        LUDORIS_TRY(judged, judgeMemory(store, second));
        verdict = judged.value();
    } else {
        analysis::ComparisonService comparisons(store);
        LUDORIS_TRY(compared, comparisons.compare(row.value().baseline, second));
        Comparison check;
        check.result = std::move(compared.value());
        for (const auto& diff : check.result.value("matrix", nlohmann::json::array())) {
            const std::string name = diff.value("field", std::string());
            if (diff.value("result", std::string()) != "differs") {
                // A driver that changed between the runs is the point of the shader question, and a caveat otherwise.
                if (diff.value("result", std::string()) == "confounder" && t->id == "shader") check.changeSeen = true;
                else if (diff.value("result", std::string()) == "confounder")
                    check.notes.push_back("The " + fieldWords(name) + " differed between the runs.");
                continue;
            }
            if (std::find(t->allowedConditions.begin(), t->allowedConditions.end(), name) != t->allowedConditions.end())
                check.changeSeen = true;
            else check.refusals.push_back("The " + fieldWords(name) + " differed too.");
        }
        {
            auto guard = store.lock();
            LUDORIS_CHECK(checkSettings(guard.db(), row.value().baseline, second, *t, check));
            LUDORIS_CHECK(checkDisplay(guard.db(), row.value().baseline, second, *t, check));
        }
        if (!check.refusals.empty()) {
            std::string what;
            for (const auto& r : check.refusals) what += (what.empty() ? "" : " ") + r;
            return makeError(ErrorCode::ValidationFailed, Subsystem::Application,
                             "No conclusion: more than the named thing changed. " + what);
        }
        LUDORIS_TRY(noise, noiseFloor(store, row.value().gameId, row.value().baseline));
        verdict = judge(*t, check.result, noise.value());
        if (t->changeMustShow && !check.changeSeen) {
            verdict.clear = verdict.supports = false;
            verdict.summary += " The change could not be confirmed from the settings or the test conditions.";
        }
        notes = std::move(check.notes);
    }
    if (const std::string words = conclusion(t->id, verdict); !words.empty()) verdict.summary += " " + words;
    notes.push_back("One pair of recordings; repeating it makes the answer firmer.");
    const nlohmann::json stored{{"clear", verdict.clear}, {"supports", verdict.supports}, {"summary", verdict.summary},
                                {"notes", notes}};
    auto guard = store.lock();
    LUDORIS_CHECK(storage::experiments::finish(guard.db(), experimentId, second, stored));
    LUDORIS_TRY(updated, storage::experiments::get(guard.db(), experimentId));
    if (!updated.value()) return makeError(ErrorCode::NotFound, Subsystem::Application, "The experiment was removed.");
    return viewOf(guard.db(), *updated.value());
}

Status removeExperiment(storage::Store& store, const std::string& experimentId) {
    auto guard = store.lock();
    return storage::experiments::remove(guard.db(), experimentId);
}

nlohmann::json experimentJson(const ExperimentView& v) {
    return nlohmann::json{{"id", v.id}, {"kind", v.templateId}, {"question", v.question}, {"change", v.change},
                          {"keepSame", v.keepSame}, {"baseline", v.baselineTitle},
                          {"candidate", v.candidateTitle.empty() ? nlohmann::json(nullptr) : nlohmann::json(v.candidateTitle)},
                          {"done", v.done}, {"summary", v.summary}, {"notes", v.notes}};
}

}  // namespace ludoris::application
