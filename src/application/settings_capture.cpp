#include "settings_capture.h"
#include "protection_policy.h"

#include "../domain/conditions.h"
#include "../inspection/settings/conditions_fill.h"
#include "../inspection/settings/take_snapshot.h"
#include "../platform/system_listings.h"
#include "../platform/text.h"

#include <chrono>
#include <map>

namespace ludoris::application {

namespace st = inspection::settings;

namespace {

// Spool records hold at most 4096 bytes of detail; one fact stays well below that.
constexpr std::size_t kMaxFactBytes = 3800;

std::int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void addLines(GameSettingsView& view, const st::SettingsSnapshot& s) {
    for (const auto& file : s.games) {
        if (file.status != MetricStatus::Ok) {
            view.notes.push_back(file.fileName + " was found but not read: " + file.reason);
            continue;
        }
        for (const auto& item : file.items) view.lines.push_back({item.key, item.value, file.fileName});
    }
    if (s.windows) {
        const auto& w = *s.windows;
        const auto onOff = [](bool b) { return std::string(b ? "on" : "off"); };
        const auto add = [&](const char* name, const std::string& value) {
            if (!value.empty()) view.lines.push_back({name, value, "Windows"});
        };
        if (w.hardwareScheduling) add("Hardware-accelerated GPU scheduling", onOff(*w.hardwareScheduling));
        add("Game Mode", w.gameMode);
        if (w.windowedOptimizations) add("Optimizations for windowed games", onOff(*w.windowedOptimizations));
        if (w.variableRefreshOptimization) add("Variable refresh rate", onOff(*w.variableRefreshOptimization));
        add("Graphics preference", w.gpuPreference);
        add("Power plan", w.powerPlan);
    }
    if (s.nvidia) {
        if (s.nvidia->status != MetricStatus::Ok) {
            if (!s.nvidia->reason.empty()) view.notes.push_back("NVIDIA profile: " + s.nvidia->reason);
        } else {
            for (const auto& n : s.nvidia->settings)
                view.lines.push_back({n.name, n.text, n.fromApplication ? "NVIDIA profile" : "NVIDIA profile (global)"});
        }
    }
}

void addConflicts(GameSettingsView& view, TestConditions conditions, const st::SettingsSnapshot& s) {
    for (const auto& c : st::fillDetectedConditions(conditions, s))
        view.conflicts.push_back("The " + c.field + " differs: " + c.first + " in the " + c.firstSource + ", " + c.second +
                                 " in the " + c.secondSource + ".");
}

}  // namespace

void to_json(nlohmann::json& j, const GameSettingsView& v) {
    nlohmann::json lines = nlohmann::json::array();
    for (const auto& l : v.lines) lines.push_back({{"name", l.name}, {"value", l.value}, {"source", l.source}});
    j = nlohmann::json{{"settings", std::move(lines)}, {"conflicts", v.conflicts}, {"notes", v.notes},
                       {"chosenFile", v.chosenFile.empty() ? nlohmann::json(nullptr) : nlohmann::json(v.chosenFile)},
                       {"foundFile", v.foundFile.empty() ? nlohmann::json(nullptr) : nlohmann::json(v.foundFile)}};
}

st::GameSettingsRequest settingsRequest(storage::Store& store, const std::optional<GameId>& game,
                                        const std::filesystem::path& executable, const st::SettingsRoots& roots) {
    st::GameSettingsRequest request;
    request.executable = executable;
    std::optional<storage::games::SettingsFileRow> row;
    if (game) {
        auto guard = store.lock();
        if (auto stored = storage::games::settingsFile(guard.db(), *game)) row = std::move(stored.value());
    }
    if (row && row->source == "player") {
        request.chosenFile = pathFromUtf8(row->path);
        return request;
    }
    if (row && row->source == "declined") return request;
    std::error_code ec;
    if (row && std::filesystem::is_regular_file(pathFromUtf8(row->path), ec)) {
        request.foundFile = pathFromUtf8(row->path);
        return request;
    }
    // Nothing remembered. A game one of the readers already knows needs no search.
    if (!st::readGameSettings(request, roots).empty()) return request;
    request.foundFile = st::locateSettingsFile(executable, roots);
    if (request.foundFile && game) {
        auto guard = store.lock();
        // Best effort: not remembering only means looking again next time.
        (void)storage::games::rememberFoundSettingsFile(guard.db(), *game, pathToUtf8(*request.foundFile));
    }
    return request;
}

st::SettingsSnapshot takeSettingsNow(const st::GameSettingsRequest& request) {
    const auto driver = st::makeSystemNvidiaDrs();
    return st::takeSettingsSnapshot(request, st::currentUserRoots(), driver.get(), nowMicros());
}

std::vector<std::pair<std::string, nlohmann::json>> settingsFacts(const st::SettingsSnapshot& snapshot) {
    std::vector<std::pair<std::string, nlohmann::json>> out;
    nlohmann::json system{{"taken_utc_us", snapshot.takenUtcMicros}, {"windows", nullptr}, {"nvidia", nullptr}};
    if (snapshot.windows) system["windows"] = *snapshot.windows;
    if (snapshot.nvidia) system["nvidia"] = *snapshot.nvidia;
    out.emplace_back("settings_system", std::move(system));
    for (std::size_t f = 0; f < snapshot.games.size(); ++f) {
        nlohmann::json header = snapshot.games[f];
        const nlohmann::json items = header.at("items");
        header["items"] = nlohmann::json::array();
        header["file"] = f;
        nlohmann::json part = header;
        for (const auto& item : items) {
            if (!part["items"].empty() && part.dump().size() + item.dump().size() > kMaxFactBytes) {
                out.emplace_back("settings_game", std::move(part));
                part = header;
            }
            part["items"].push_back(item);
        }
        out.emplace_back("settings_game", std::move(part));
    }
    TestConditions detected;
    (void)st::fillDetectedConditions(detected, snapshot);
    out.emplace_back("conditions_detected", nlohmann::json(detected));
    return out;
}

std::optional<st::SettingsSnapshot> snapshotFromFacts(const std::vector<storage::FactRow>& facts) {
    st::SettingsSnapshot out;
    bool found = false;
    std::map<std::int64_t, nlohmann::json> files;
    try {
        for (const auto& fact : facts) {
            if (fact.kind == "settings_system") {
                found = true;
                out.takenUtcMicros = fact.value.value("taken_utc_us", std::int64_t{0});
                if (fact.value.contains("windows") && !fact.value.at("windows").is_null())
                    out.windows = fact.value.at("windows").get<st::WindowsSettings>();
                if (fact.value.contains("nvidia") && !fact.value.at("nvidia").is_null())
                    out.nvidia = fact.value.at("nvidia").get<st::NvidiaProfile>();
            } else if (fact.kind == "settings_game") {
                const auto index = fact.value.value("file", std::int64_t{0});
                auto [it, added] = files.emplace(index, fact.value);
                if (!added)
                    for (const auto& item : fact.value.at("items")) it->second["items"].push_back(item);
            }
        }
        for (const auto& [index, file] : files) out.games.push_back(file.get<st::GameSettingsFile>());
    } catch (const std::exception&) {
        return std::nullopt;
    }
    if (!found && files.empty()) return std::nullopt;
    return out;
}

capture::CaptureDeps captureDeps(storage::Store& store, std::shared_ptr<inventory::HardwareService> hardware) {
    capture::SystemDepsOptions options;
    options.settingsSnapshot = [&store](const std::filesystem::path& executable) {
        std::optional<GameId> game;
        {
            auto guard = store.lock();
            if (const auto found = storage::games::gameForProgram(guard.db(), pathToUtf8(executable))) game = found.value();
        }
        return settingsFacts(takeSettingsNow(settingsRequest(store, game, executable, st::currentUserRoots())));
    };
    auto deps = capture::makeSystemCaptureDeps(store, std::move(hardware), options);
    deps.launchCheck = [&store, listings = windowsListings()](const GameId& game, std::uint32_t pid) {
        return checkGameLaunch(store, game, pid, *listings);
    };
    return deps;
}

Result<GameSettingsView> gameSettingsNow(storage::Store& store, const GameId& game) {
    std::optional<std::string> program;
    {
        auto guard = store.lock();
        LUDORIS_TRY(row, storage::games::get(guard.db(), game));
        program = row.value().profile.selectedPath;
    }
    if (!program)
        return makeError(ErrorCode::InvalidState, Subsystem::Application,
                         "The program's location was not kept for this game, so its settings cannot be found.");
    const auto request = settingsRequest(store, game, pathFromUtf8(*program), st::currentUserRoots());
    const auto snapshot = takeSettingsNow(request);
    GameSettingsView view;
    if (request.chosenFile) view.chosenFile = pathToUtf8(request.chosenFile->filename());
    if (request.foundFile) view.foundFile = pathToUtf8(request.foundFile->filename());
    addLines(view, snapshot);
    addConflicts(view, TestConditions{}, snapshot);
    return view;
}

Status chooseSettingsFile(storage::Store& store, const GameId& game, const std::optional<std::filesystem::path>& file) {
    auto guard = store.lock();
    std::optional<std::string> path;
    if (file) path = pathToUtf8(*file);
    return storage::games::setSettingsFile(guard.db(), game, path);
}

Result<GameSettingsView> sessionSettings(storage::Store& store, const SessionId& session) {
    auto guard = store.lock();
    LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
    LUDORIS_TRY(facts, storage::facts::forSession(guard.db(), session));
    GameSettingsView view;
    const auto snapshot = snapshotFromFacts(facts.value());
    if (!snapshot) return view;
    addLines(view, *snapshot);
    TestConditions conditions;
    if (!row.value().conditions.empty()) {
        try {
            from_json(row.value().conditions, conditions);
        } catch (const std::exception& e) {
            return makeError(ErrorCode::IntegrityError, Subsystem::Application, "The stored test conditions cannot be read.", e.what());
        }
    }
    addConflicts(view, conditions, *snapshot);
    return view;
}

Result<std::vector<std::string>> sessionSettingChanges(storage::Store& store, const SessionId& before, const SessionId& after) {
    auto guard = store.lock();
    LUDORIS_TRY(a, storage::facts::forSession(guard.db(), before));
    LUDORIS_TRY(b, storage::facts::forSession(guard.db(), after));
    std::vector<std::string> out;
    const auto first = snapshotFromFacts(a.value());
    const auto second = snapshotFromFacts(b.value());
    if (!first || !second) return out;
    for (const auto& c : st::settingsChanges(*first, *second)) {
        const std::string from = c.before.empty() ? "not set" : c.before;
        const std::string to = c.after.empty() ? "not set" : c.after;
        out.push_back(c.key + " (" + c.source + "): " + from + " to " + to);
    }
    return out;
}

}  // namespace ludoris::application
