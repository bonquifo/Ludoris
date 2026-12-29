#pragma once
// Game, Windows and driver settings around recordings (GAME_INSIGHT_PLAN WP4): what a recording stores when it starts,
// how it is read back, and what the profile shows now. Everything is read-only; only recognized keys are kept.
#include "../capture/default_deps.h"
#include "../inspection/settings/settings_snapshot.h"
#include "../inventory/hardware_service.h"
#include "../storage/repositories.h"
#include "../storage/store.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

// The capture providers of this PC, with the settings snapshot taken when a recording starts. Every caller that records
// uses this, so no recording is made without it.
capture::CaptureDeps captureDeps(storage::Store& store, std::shared_ptr<inventory::HardwareService> hardware);

// Reads the settings of the program now.
inspection::settings::SettingsSnapshot takeSettingsNow(const std::filesystem::path& executable,
                                                       const std::optional<std::filesystem::path>& chosenFile);

// A snapshot as the facts a recording stores, each small enough for one spool record, and back again.
std::vector<std::pair<std::string, nlohmann::json>> settingsFacts(const inspection::settings::SettingsSnapshot& snapshot);
std::optional<inspection::settings::SettingsSnapshot> snapshotFromFacts(const std::vector<storage::FactRow>& facts);

struct SettingLine {
    std::string name;
    std::string value;
    std::string source;   // "settings file name", "Windows", "NVIDIA profile"
};
struct GameSettingsView {
    std::vector<SettingLine> lines;
    std::vector<std::string> conflicts;      // where two sources disagree, as a sentence
    std::vector<std::string> notes;          // a source that could not be read, and why
    std::string chosenFile;                  // the name of the player's file; empty when none
};
void to_json(nlohmann::json& j, const GameSettingsView& v);

// What the settings say now. Fails only when the game is unknown or its program path was not kept.
Result<GameSettingsView> gameSettingsNow(storage::Store& store, const GameId& game);
// Remembers (or with nullopt forgets) the settings file the player chose.
Status chooseSettingsFile(storage::Store& store, const GameId& game, const std::optional<std::filesystem::path>& file);

// Settings recorded with a session: every line, and the conflicts with the session's own conditions.
Result<GameSettingsView> sessionSettings(storage::Store& store, const SessionId& session);
// Settings that differ between two recordings, one sentence each. Empty when either has none.
Result<std::vector<std::string>> sessionSettingChanges(storage::Store& store, const SessionId& before, const SessionId& after);

}  // namespace ludoris::application
