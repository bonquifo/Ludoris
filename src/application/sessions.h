#pragma once
// The session history (screen 15) and the wording for a recording's settings, shared by every screen that names a run.
#include "../analysis/compare/run_descriptor.h"
#include "library.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

// A retest differs from an earlier recording of the same route in exactly one stated setting.
enum class RunRole { Baseline, Retest, FollowUp, Imported, Unfinished };
const char* roleName(RunRole role);

// "3840×2160" is said as "4K"; other sizes are written out.
std::string resolutionText(int width, int height);
// The settings the player stated, "4K · High · Native · Ray tracing off"; unknown settings are left out.
std::string fullSettingsText(const TestConditions& conditions);
// A short name for one run: its label, else what it was recorded with, else "Recording".
std::string runTitle(const TestConditions& conditions, const std::optional<std::string>& label);
TestConditions storedConditions(const nlohmann::json& conditions);   // an unreadable document gives all-unknown settings

struct RunRow {
    SessionId id;
    RunRole role = RunRole::Baseline;
    std::string title;
    std::string subtitle;                 // "Retest · Today"
    std::string duration;
    std::optional<double> avgFps;
    std::optional<double> onePercentLowFps;
    std::optional<SessionId> compareWith; // the recording a retest changed one setting from
    bool completed = false;               // only a finished recording is part of the game analysis
    bool included = true;                 // false when the player left it out of the game analysis
};

struct RunGroup {
    std::string title;                    // "Same route · City center"
    std::vector<RunRow> runs;             // newest first
};

struct HistoryView {
    GameId game;
    std::string gameName;
    std::vector<RunGroup> groups;
    int runs = 0;
    std::optional<std::pair<SessionId, SessionId>> latestRetest;   // {baseline, retest}
    bool retainRaw = false;
};

// Analyses finished recordings that have no stored summaries yet, so it needs a writable store.
Result<HistoryView> loadHistory(storage::Store& store, const GameId& game, const Now& now);

}  // namespace ludoris::application
