#include "engine_section.h"

#include "../inspection/inspection_service.h"
#include "../storage/repositories.h"

#include <algorithm>

namespace ludoris::application {

namespace {

std::string text(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::int64_t count(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_number_integer() ? it->get<std::int64_t>() : 0;
}

std::string times(std::int64_t n, const char* what) {
    return std::to_string(n) + " " + what + (n == 1 ? "" : "s");
}

}  // namespace

std::vector<EngineLine> engineLogLines(const nlohmann::json& log) {
    std::vector<EngineLine> out;
    if (!log.is_object()) return out;
    const std::string how = "The game's own log, read after it closed.";
    const auto add = [&](std::string sentence) { out.push_back({"log", std::move(sentence), how, true}); };
    const std::string status = text(log, "status");
    if (status == "not_written") {
        add(text(log, "engine") == "unreal" ? "This game writes no log (common for shipped Unreal games)."
                                            : "No log of this game was found.");
        return out;
    }
    if (status == "not_this_run") {
        add("The log on disk was not written during the recording, so nothing was read from it.");
        return out;
    }
    if (status != "ok") {
        add("The game's log could not be read.");
        return out;
    }
    const nlohmann::json values = log.value("values", nlohmann::json::object());
    if (const auto v = text(values, "engine_version"); !v.empty()) add("It ran on engine version " + v + ".");
    if (const auto api = text(values, "graphics_api"); !api.empty()) {
        std::string s = "It drew with " + api;
        if (const auto level = text(values, "feature_level"); !level.empty()) s += " at feature level " + level;
        if (const auto model = text(values, "shader_model"); !model.empty()) s += " at " + model;
        add(s + ".");
    }
    if (const auto gpu = text(values, "gpu"); !gpu.empty()) add("It chose the " + gpu + " to draw on.");
    if (const auto vram = text(values, "vram_mb"); !vram.empty()) add("It saw " + vram + " MB of graphics memory.");
    if (const auto workers = text(values, "job_workers"); !workers.empty())
        add(text(log, "engine") == "unreal" ? "Its task graph started " + workers + " threads."
                                            : "Its job system started " + workers + " worker threads.");
    if (const auto it = log.find("memory_setup"); it != log.end() && it->is_object() && !it->empty())
        add("It reported how Unity's memory was set up (" + times(static_cast<std::int64_t>(it->size()), "value") + ").");
    const nlohmann::json counts = log.value("counts", nlohmann::json::object());
    if (const auto n = count(counts, "shader_messages"); n > 0)
        add("It logged " + times(n, "message") + " about compiling shaders or pipeline states.");
    if (const auto n = count(counts, "load_errors"); n > 0) add("It logged " + times(n, "error") + " while loading files.");
    if (log.value("crash", false)) add("It logged a crash.");
    if (out.empty()) add("The log held none of the values Ludoris recognizes.");
    return out;
}

Result<EngineSection> engineSection(storage::Store& store, const GameId& game) {
    EngineSection out;
    inspection::InspectionService service(store);
    LUDORIS_TRY(latest, service.latest(game));
    if (latest.value() && latest.value()->record.status != InspectionStatus::Failed) {
        if (const auto it = latest.value()->record.facts.find("engine");
            it != latest.value()->record.facts.end() && it->is_object())
            out.engine = it->value("engine", "");
        for (const auto& e : latest.value()->evidence)
            // Earlier versions called any unmarked program name a Development build, which it does not show.
            if (e.source == "engine_files" && e.status == MetricStatus::Ok && !e.conclusion.starts_with("It is a Development build"))
                out.lines.push_back({e.peField.value_or("build"), e.conclusion, e.explanation,
                                     e.strength == EvidenceStrength::Strong});
    }
    auto guard = store.lock();
    LUDORIS_TRY(sessions, storage::sessions::forGame(guard.db(), game));
    auto newest = sessions.value();
    std::stable_sort(newest.begin(), newest.end(),
                     [](const auto& a, const auto& b) { return a.createdUtc.value > b.createdUtc.value; });
    // The newest log that could be read; failing that, what the newest attempt found.
    std::optional<nlohmann::json> log;
    for (const auto& s : newest) {
        LUDORIS_TRY(facts, storage::facts::forSession(guard.db(), s.id, "engine_log"));
        if (facts.value().empty()) continue;
        const auto& value = facts.value().back().value;
        if (!log) log = value;
        if (text(value, "status") == "ok") {
            log = value;
            break;
        }
    }
    if (log) {
        if (out.engine.empty()) out.engine = text(*log, "engine");
        for (auto& line : engineLogLines(*log)) out.lines.push_back(std::move(line));
    }
    return out;
}

void to_json(nlohmann::json& j, const EngineSection& section) {
    auto lines = nlohmann::json::array();
    for (const auto& l : section.lines)
        lines.push_back({{"area", l.area}, {"text", l.text}, {"how", l.how}, {"observed", l.observed}});
    j = {{"engine", section.engine}, {"lines", lines}};
}

}  // namespace ludoris::application
