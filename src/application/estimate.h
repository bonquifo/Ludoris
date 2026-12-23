#pragma once
// Before you play (screen 06) and Compare builds (screen 12). A frame rate is shown only when recorded runs support it:
// measured on this configuration, or scaled across one change that passed held-out validation. Otherwise the view names
// the missing evidence and carries no number.
#include "sessions.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

enum class FigureKind { Measured, Estimated, None };

struct Figure {
    FigureKind kind = FigureKind::None;
    std::optional<double> low, high;           // equal when a single value is all there is
    std::string text;                          // "52–63", "56.2", or empty
    int runs = 0;
};

struct EstimateView {
    GameId game;
    std::string gameName;
    std::string subtitle;                      // "Game / GeForce RTX 5090"
    Figure figure;                             // average FPS
    std::string basis;                         // "Based on 3 comparable recordings"
    std::string verdict;                       // about the target; empty without a figure
    std::optional<double> targetFps;
    std::vector<std::pair<std::string, std::string>> conditionRows;
    std::string reliability;
    std::vector<std::string> needed;           // what would make an estimate possible
    std::string constraintTitle, constraintText;
    bool limitedEvidence = true;
};

// The settings of the game's newest recording, to start an estimate or a capture from; all unknown before the first.
Result<TestConditions> lastConditions(storage::Store& store, const GameId& game);

Result<EstimateView> loadEstimate(storage::Store& store, const GameId& game, const TestConditions& conditions);

struct BuildRow {
    std::string name;                          // the graphics card
    bool thisPc = false;
    Figure figure;
    std::string note;                          // why there is no figure
};

struct CompareView {
    GameId game;
    std::string subtitle;                      // "Game / Same route · 4K · High"
    std::vector<BuildRow> rows;
    std::optional<double> targetFps;
    std::vector<std::pair<std::string, std::string>> fixed;   // the components that do not vary
    std::string changes;
    std::string missing;
    std::optional<SessionId> baseline;         // empty until the game has a recording made here
};

// `extraCards` are graphics card names the player typed; specifications alone never give them a figure.
Result<CompareView> loadCompare(storage::Store& store, const GameId& game, const std::vector<std::string>& extraCards = {});

}  // namespace ludoris::application
