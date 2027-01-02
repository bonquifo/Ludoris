#pragma once
// GAME_PAGE_PLAN WP5: one answer about a game from all of its recordings on this PC. Pure: everything comes from the
// arguments. Recordings are grouped into setups (same build, hardware, driver, settings and kind); the numbers, findings,
// strengths and weaknesses describe one setup, by default the one of the newest recording. A missing value stays absent.
#include "../compare/fields.h"
#include "../model/performance_model.h"
#include "game_rules_config.h"
#include "summary_types.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis::game {

// One rule's outcome in one recording.
struct RuleSeen {
    std::string ruleId, title;
    std::string state;                        // triggered | not_triggered | not_evaluable
    std::string classification, confidence, severity, plain;
    double share = 0;                         // supporting share of the recording
};

// Measured qualities of one recording; absent = not recorded.
struct Signals {
    std::optional<double> busiestThreadP95;   // share of one core, 0..1
    std::optional<double> gameCoresP95;       // cores kept busy
    std::optional<int> logicalProcessors;
    std::optional<double> vramPeakShare;      // 0..1 of the card's memory
    std::optional<double> ramAvailableMinShare;
    std::optional<bool> heatOrHardwareSlowdown;
    std::optional<double> shownShare;         // frames shown / frames drawn
};

struct RecordingFacts {
    std::string sessionId;
    std::int64_t startUtc = 0;                // microseconds
    bool imported = false;                    // from another PC
    bool leftOutByPlayer = false;
    bool detailed = false;
    FieldMap fields;
    double activeSeconds = 0;
    std::int64_t frames = 0;                  // eligible intervals
    std::vector<std::int64_t> histogram;      // 0.25 ms bins below 100 ms
    std::int64_t overflowCount = 0;           // intervals of 100 ms or longer
    double overflowDurationMs = 0;
    std::optional<std::int64_t> shownFrames;
    std::optional<double> shownSeconds;
    std::int64_t stutters = 0;
    std::optional<double> stallSeconds;       // time spent in the stalled frames of those stutters; absent when not looked for
    std::optional<double> longestStallMs;     // the longest single frame among them
    std::string pace = "not_determined";      // gpu | cpu | display_cap | not_determined
    std::vector<RuleSeen> rules;
    Signals measured;
    std::vector<double> stutterSeconds;                        // when each stutter started
    std::vector<std::pair<double, double>> privateBytes;       // the game's private memory over time (seconds, bytes)
    std::optional<double> shaderCacheGrowth;                   // driver shader caches, bytes added during the recording
    // GAME_SUMMARY_PLAN: the performance model, the caps in force and what the sensors and the hardware said.
    std::optional<PerformanceModel> model;
    std::optional<double> capFps;
    std::string capSource;                                     // game_settings | driver_profile | player
    std::optional<bool> vsyncOn;
    std::optional<double> refreshHz;
    Telemetry telemetry;
    std::vector<HardwareCheck> hardware;
};

// What the game's files say that bears on the patterns.
struct GameContext {
    std::string engine;                       // unity | unreal | empty
    bool pipelineCache = false;               // an Unreal game that ships one
};

enum class RuleStatus { Recurring, Occasional, SeenOnce, GoneAfterChange, NotSeen, CannotCheck };
const char* ruleStatusName(RuleStatus status);

struct Numbers {
    int recordings = 0;
    double seconds = 0;
    std::int64_t frames = 0;
    std::optional<double> avgFps, onePercentLowFps, p50Ms, p95Ms, p99Ms, shownFps, stuttersPerHour;
    std::optional<double> lowestAvgFps, highestAvgFps, lowestLowFps, highestLowFps;   // spread between recordings
    std::optional<double> stallShare;         // stall rate: the share (0..1) of recorded time spent in stalled frames
    std::optional<double> longestStallMs;
};

struct RuleRow {
    std::string ruleId, title;
    RuleStatus status = RuleStatus::NotSeen;
    int triggered = 0, evaluated = 0, total = 0;
    double share = 0;                         // of the time of the recordings it was triggered in
    std::string confidence, severity, classification, plain;
    std::string clearestSession;              // the recording that shows it most
};

struct Item {
    std::string id;                           // rule id for weaknesses, catalogue id for strengths
    std::string text;
    std::vector<std::string> sessions, rules, metrics;
};

struct FieldChange {
    std::string field;
    std::string current, other;               // empty = not stated
};

struct Setup {
    std::vector<std::string> sessions;        // newest first
    FieldMap fields;                          // what the recordings of the setup agree on
    bool detailed = false;
    int unstated = 0;                         // recordings that do not say even the resolution
    double seconds = 0;
    std::vector<FieldChange> differences;     // from the current setup
    Numbers numbers;
};

struct TrendPoint {
    std::string sessionId;
    std::int64_t startUtc = 0;
    std::optional<double> avgFps, onePercentLowFps;
    std::vector<std::string> changed;         // fields that changed since the recording before
    int setup = 0;
};

struct LeftOut {
    std::string sessionId;
    std::string reason;
};

struct GameAnalysis {
    std::string version;
    std::vector<Setup> setups;                // the current one first
    int currentSetup = 0;
    std::optional<int> shown;                 // which setup the rest describes; empty = all setups mixed
    Numbers numbers;
    std::vector<std::string> sessions;        // the recordings behind `numbers`
    std::vector<RuleRow> rules;               // recurring first
    std::vector<Item> strengths, weaknesses;
    std::string strengthsNote;                // why no strengths are named; empty otherwise
    std::string paceBy = "not_determined";
    int paceCount = 0, paceTotal = 0;
    std::vector<std::string> verdict;         // short sentences, in order
    std::vector<std::string> patterns;        // when stutters happen, within and across recordings
    std::vector<std::string> whatChanged;
    std::vector<TrendPoint> trend;            // oldest first, every included recording
    std::vector<LeftOut> leftOut;
    std::vector<std::string> otherPcs;        // imported recordings
    std::string openQuestion;                 // experiment template id; empty when none
    std::string method;
    GameSummary summary;                      // of the recordings behind `numbers`
};

struct SetupChoice {
    enum class Kind { Current, All, Index };
    Kind kind = Kind::Current;
    int index = 0;
};

GameAnalysis analyzeGame(std::vector<RecordingFacts> recordings, const SetupChoice& choice = {}, const GameRulesConfig& config = {},
                         const GameContext& context = {});

// "Resolution", "Graphics driver" and the like.
std::string fieldTitle(const std::string& field);

}  // namespace ludoris::analysis::game
