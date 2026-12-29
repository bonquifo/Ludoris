#pragma once
// Findings and retest (screen 11) and the retest comparison (screen 17). The rules and their wording come from the
// analysis; this only arranges them. A single pair of runs is described as measured, never as proof of a cause.
#include "sessions.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

enum class Badge { Observed, Likely, Possible, Unresolved, Clear };
const char* badgeText(Badge badge);

struct FindingRow {
    std::string ruleId;                        // empty for the stalls no rule explains
    std::string title;
    Badge badge = Badge::Clear;
    std::string text;
    std::vector<std::string> alternatives;
    std::vector<std::string> limitations;
};

struct NextTest {
    std::string ruleId;
    std::string title;                         // "Lower render resolution"
    std::string text;
    std::vector<std::pair<std::string, std::string>> settings;   // what the baseline was recorded with
};

struct FindingsView {
    SessionId session;
    GameId game;
    std::string subtitle;
    std::vector<FindingRow> findings;          // limits first, then stalls, then what was ruled out
    std::vector<std::string> alsoClear;        // other checks that found no sign of a limit
    std::vector<std::pair<std::string, std::string>> notChecked;   // {check, why it could not run}
    std::optional<NextTest> next;
    std::optional<double> traceSeconds;        // the longest stall
    TestConditions conditions;                 // of this recording, to pre-fill a retest
};

Result<FindingsView> loadFindings(storage::Store& store, const SessionId& session);

struct MetricChange {
    std::string title;                         // "Average FPS"
    std::optional<double> baseline, candidate, percent;
    std::string text;
};

struct RetestView {
    GameId game;
    SessionId baseline, candidate;
    std::string subtitle;
    std::string baselineTitle, candidateTitle;
    std::string sameText;                      // what was held the same
    std::string tag;                           // "One setting changed"
    std::vector<MetricChange> metrics;         // average FPS, 1% low
    std::string headline, text;
    std::vector<std::string> caveats;
    bool hitches = false;                      // the retest still has stalls
    std::vector<std::string> settingChanges;   // game, Windows and driver settings that differ between the two
};

Result<RetestView> loadRetest(storage::Store& store, const SessionId& baseline, const SessionId& candidate);

}  // namespace ludoris::application
