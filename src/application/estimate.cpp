#include "estimate.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/predict/prediction_service.h"
#include "../analysis/services/diagnostic_service.h"
#include "format.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace ludoris::application {
namespace {

struct GameFacts {
    std::string name;
    std::vector<storage::SessionRow> sessions;   // newest first
};

Result<GameFacts> facts(storage::Store& store, const GameId& game) {
    auto guard = store.lock();
    GameFacts out;
    LUDORIS_TRY(profileResult, storage::games::get(guard.db(), game));
    auto& profile = profileResult.value();
    out.name = profile.profile.displayName;
    LUDORIS_TRY(sessionsResult, storage::sessions::forGame(guard.db(), game));
    auto& sessions = sessionsResult.value();
    out.sessions = std::move(sessions);
    std::stable_sort(out.sessions.begin(), out.sessions.end(), [](const auto& a, const auto& b) {
        return (a.startUtc ? a.startUtc->value : 0) > (b.startUtc ? b.startUtc->value : 0);
    });
    return out;
}

const storage::SessionRow* newestRecording(const GameFacts& f) {
    for (const auto& s : f.sessions)
        if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local && s.kind == SessionKind::Baseline) return &s;
    return nullptr;
}

Result<analysis::GameRuns> runsOf(storage::Store& store, const GameId& game, const GameFacts& f) {
    for (const auto& s : f.sessions)
        if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local) (void)analysis::ensureAnalyzed(store, s.id);
    auto guard = store.lock();
    return analysis::loadGameRuns(guard.db(), game);
}

const analysis::RunDescriptor* find(const analysis::GameRuns& runs, const SessionId& id) {
    for (const auto& r : runs.runs)
        if (r.sessionId == id.toString()) return &r;
    return nullptr;
}

std::string label(const analysis::RunDescriptor* run, const char* key) {
    if (!run) return {};
    const auto it = run->labels.find(key);
    return it == run->labels.end() ? std::string() : it->second;
}

std::string fieldOf(const analysis::RunDescriptor* run, const char* key) {
    if (!run) return {};
    const auto it = run->fields.find(key);
    return it == run->fields.end() ? std::string() : it->second;
}

std::optional<double> numberAt(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return std::nullopt;
    return it->get<double>();
}

std::vector<std::string> strings(const nlohmann::json& j, const char* key) {
    std::vector<std::string> out;
    if (const auto it = j.find(key); it != j.end() && it->is_array())
        for (const auto& value : *it)
            if (value.is_string()) out.push_back(value.get<std::string>());
    return out;
}

// The average-FPS figure of an estimate document: a range, the measured points when there are too few for one, or none.
Figure figureOf(const nlohmann::json& result) {
    Figure out;
    const std::string status = result.value("status", "");
    if (status != "measured_reference" && status != "estimated") return out;
    const auto it = result.find("avgFps");
    if (it == result.end() || !it->is_object()) return out;
    out.kind = status == "estimated" ? FigureKind::Estimated : FigureKind::Measured;
    out.runs = result.value("independentRuns", 0);
    out.low = numberAt(*it, "low");
    out.high = numberAt(*it, "high");
    if (!out.low || !out.high) {
        for (const auto& point : it->value("points", nlohmann::json::array()))
            if (const auto fps = numberAt(point, "fps")) {
                out.low = out.low ? std::min(*out.low, *fps) : *fps;
                out.high = out.high ? std::max(*out.high, *fps) : *fps;
            }
    }
    if (!out.low || !out.high) return Figure{};
    const bool single = std::fabs(*out.high - *out.low) < 0.05;
    const int decimals = *out.high >= 100 || out.kind == FigureKind::Estimated ? 0 : 1;
    out.text = single ? number(*out.low, decimals) : number(*out.low, decimals) + "\xE2\x80\x93" + number(*out.high, decimals);
    return out;
}

std::string verdictOf(const Figure& figure, const std::optional<double>& target) {
    if (figure.kind == FigureKind::None || !target) return {};
    const std::string fps = number(*target, 0) + " FPS";
    const bool measured = figure.kind == FigureKind::Measured;
    if (*figure.low >= *target) return measured ? fps + " was met in every comparable recording." : fps + " is within reach across the estimated range.";
    if (*figure.high < *target) return measured ? fps + " was not reached in any comparable recording." : fps + " is above the estimated range.";
    return fps + " is possible, but not in every case.";
}

Result<nlohmann::json> estimateFor(storage::Store& store, const GameId& game, const TestConditions& conditions,
                                   const nlohmann::json& hardware) {
    nlohmann::json config = {{"game", game.toString()}};
    if (!hardware.empty()) config["hardware"] = hardware;
    analysis::predict::PredictionService predictions(store);
    return predictions.estimate(config, conditions, conditions.targetFps);
}

std::vector<std::pair<std::string, std::string>> conditionRowsOf(const TestConditions& c) {
    const auto stated = [](std::string text) { return text.empty() ? std::string("Not stated") : text; };
    std::string size;
    if (c.width.value && c.height.value) size = std::to_string(*c.width.value) + " \xC3\x97 " + std::to_string(*c.height.value);
    TestConditions rendering;
    rendering.upscaler = c.upscaler;
    rendering.renderScale = c.renderScale;
    std::string renderingText = fullSettingsText(rendering);
    if (c.frameGeneration.value == OnOffUnknown::On) renderingText += (renderingText.empty() ? "" : kDot) + std::string("Frame generation");
    if (c.frameGeneration.value == OnOffUnknown::Off) renderingText += (renderingText.empty() ? "" : kDot) + std::string("No frame generation");
    std::string rays;
    if (c.rayTracing.value == RayTracingMode::Off) rays = "Off";
    if (c.rayTracing.value == RayTracingMode::On) rays = "On";
    if (c.rayTracing.value == RayTracingMode::PathTracing) rays = "Path tracing";
    return {{"Resolution", stated(size)},
            {"Quality preset", stated(c.qualityPreset.value.value_or(std::string()))},
            {"Rendering", stated(renderingText)},
            {"Ray tracing", stated(rays)},
            {"Route", stated(c.routeId)},
            {"Target", c.targetFps ? number(*c.targetFps, 0) + " FPS" : std::string("Not set")}};
}

}  // namespace

Result<TestConditions> lastConditions(storage::Store& store, const GameId& game) {
    LUDORIS_TRY(fResult, facts(store, game));
    auto& f = fResult.value();
    const auto* newest = newestRecording(f);
    return newest ? storedConditions(newest->conditions) : TestConditions{};
}

Result<EstimateView> loadEstimate(storage::Store& store, const GameId& game, const TestConditions& conditions) {
    LUDORIS_TRY(fResult, facts(store, game));
    auto& f = fResult.value();
    LUDORIS_TRY(runsResult, runsOf(store, game, f));
    auto& runs = runsResult.value();
    LUDORIS_TRY(resultResult, estimateFor(store, game, conditions, nlohmann::json::object()));
    auto& result = resultResult.value();

    EstimateView view;
    view.game = game;
    view.gameName = f.name;
    view.targetFps = conditions.targetFps;
    view.conditionRows = conditionRowsOf(conditions);
    const auto* newest = newestRecording(f);
    const std::string gpu = label(newest ? find(runs, newest->id) : nullptr, "gpu_name");
    view.subtitle = gpu.empty() ? f.name : f.name + " / " + gpu;

    view.figure = figureOf(result);
    view.needed = strings(result, "missingEvidence");
    const auto caveats = strings(result, "caveats");
    const int count = view.figure.runs;
    const std::string recordings = std::to_string(count) + (count == 1 ? " comparable recording" : " comparable recordings");
    switch (view.figure.kind) {
        case FigureKind::Measured: view.basis = "Measured in " + recordings; break;
        case FigureKind::Estimated: view.basis = "Estimated from " + recordings; break;
        case FigureKind::None: view.basis = "No comparable sessions: record a baseline"; break;
    }
    view.verdict = verdictOf(view.figure, view.targetFps);
    view.limitedEvidence = view.figure.kind != FigureKind::Measured || view.figure.runs < 3;
    if (view.figure.kind == FigureKind::None) {
        for (const auto& reason : strings(result, "reasons")) view.reliability += (view.reliability.empty() ? "" : "; ") + reason;
        if (!view.reliability.empty()) view.reliability = "No figure is shown because " + view.reliability + ".";
    } else {
        for (const auto& caveat : caveats) view.reliability += (view.reliability.empty() ? "" : " ") + caveat;
    }

    if (newest) {
        analysis::DiagnosticService diagnostics(store);
        LUDORIS_TRY(findingsResult, diagnostics.findings(newest->id));
        auto& findings = findingsResult.value();
        for (const auto& finding : findings)
            if (finding.value("state", "") == "triggered") {
                view.constraintTitle = finding.value("title", "");
                view.constraintText = finding.value("plain", "");
                break;
            }
        if (view.constraintTitle.empty()) {
            view.constraintTitle = "No clear constraint";
            view.constraintText = "The latest recording showed no sustained limit.";
        }
    } else {
        view.constraintTitle = "Not known yet";
        view.constraintText = "Record a session and Ludoris will look for what held it back.";
    }
    return view;
}

Result<CompareView> loadCompare(storage::Store& store, const GameId& game, const std::vector<std::string>& extraCards) {
    LUDORIS_TRY(fResult, facts(store, game));
    auto& f = fResult.value();
    LUDORIS_TRY(runsResult, runsOf(store, game, f));
    auto& runs = runsResult.value();
    CompareView view;
    view.game = game;
    view.subtitle = f.name;
    const auto* newest = newestRecording(f);
    if (!newest) {
        view.missing = "Record a session of this game first. A comparison needs a measured starting point.";
        return view;
    }
    view.baseline = newest->id;
    const TestConditions conditions = storedConditions(newest->conditions);
    view.targetFps = conditions.targetFps;
    const auto* base = find(runs, newest->id);
    const std::string settings = fullSettingsText(conditions);
    if (!conditions.routeId.empty()) view.subtitle += " / " + conditions.routeId;
    if (!settings.empty()) view.subtitle += " / " + settings;

    const std::string ram = fieldOf(base, analysis::field::kRamCapacity);
    const std::string speed = fieldOf(base, analysis::field::kRamSpeed);
    std::string storageText = fieldOf(base, analysis::field::kStorageClass) == "nvme" ? "NVMe" : fieldOf(base, analysis::field::kStorageClass);
    if (const auto link = fieldOf(base, analysis::field::kStorageLink); !link.empty()) storageText += " " + link;
    const auto orDash = [](std::string text) { return text.empty() ? std::string(kDash) : text; };
    view.fixed = {{"CPU", orDash(label(base, "cpu_name"))},
                  {"RAM", orDash(speed.empty() ? ram : ram + kDot + speed)},
                  {"Storage", orDash(storageText)}};

    const auto row = [&](const std::string& name, const nlohmann::json& hardware, bool thisPc) -> Result<BuildRow> {
        LUDORIS_TRY(resultResult, estimateFor(store, game, conditions, hardware));
        auto& result = resultResult.value();
        BuildRow out;
        out.name = name;
        out.thisPc = thisPc;
        out.figure = figureOf(result);
        if (out.figure.kind == FigureKind::None) {
            const auto needed = strings(result, "missingEvidence");
            out.note = needed.empty() ? "No comparable recording." : needed.front();
        }
        return out;
    };

    const std::string ownGpu = label(base, "gpu_name");
    LUDORIS_TRY(ownResult, row(ownGpu.empty() ? std::string("This PC") : ownGpu, nlohmann::json::object(), true));
    auto& own = ownResult.value();
    view.rows.push_back(std::move(own));
    // Other graphics cards that recordings of this game were made with (imported reference records, or an earlier card).
    std::set<std::string> seen{fieldOf(base, analysis::field::kGpu)};
    for (auto run = runs.runs.rbegin(); run != runs.runs.rend(); ++run) {
        const std::string card = fieldOf(&*run, analysis::field::kGpu);
        if (card.empty() || !seen.insert(card).second) continue;
        const std::string name = label(&*run, "gpu_name");
        LUDORIS_TRY(otherResult, row(name.empty() ? card : name, {{"fromSession", run->sessionId}}, false));
        auto& other = otherResult.value();
        view.rows.push_back(std::move(other));
    }
    for (const auto& name : extraCards) {
        if (name.empty() || name.size() > 128) continue;
        LUDORIS_TRY(otherResult, row(name, {{"gpu", name}}, false));
        auto& other = otherResult.value();
        view.rows.push_back(std::move(other));
    }
    view.changes = "Only the graphics card varies. Figures come from recordings of this game with matching settings.";
    for (const auto& r : view.rows)
        if (r.figure.kind == FigureKind::None) {
            view.missing = "No recording of " + r.name + " matches this scene. Specifications alone cannot predict a frame rate.";
            break;
        }
    return view;
}

}  // namespace ludoris::application
