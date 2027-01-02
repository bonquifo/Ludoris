#pragma once
// The game page's answer from all of a game's recordings (GAME_PAGE_PLAN WP5): loads what each recording measured,
// hands it to the analysis, and names the recordings and setups the way the player knows them.
#include "../analysis/game/game_analysis.h"
#include "flow.h"
#include "library.h"

#include <functional>
#include <string>
#include <vector>

namespace ludoris::application {

struct GameRecording {
    SessionId id;
    std::string title;                       // "4K · High · Native", or the player's label
    std::string when;                        // "Today"
    std::string length;                      // "34 min"
    std::int64_t startUtc = 0;
    bool imported = false;
    bool leftOut = false;                    // by the player
    bool detailed = false;
};

struct GameAnalysisView {
    GameId game;
    std::string gameName;
    analysis::game::GameAnalysis result;
    std::vector<GameRecording> recordings;   // finished recordings, newest first
    std::vector<std::string> setupNames;     // one per result.setups

    const GameRecording* find(const std::string& sessionId) const;
};

// Analyses finished recordings that have not been analysed yet (a writable store), reporting how far it is.
using AnalysisProgress = std::function<void(int done, int total)>;
Result<GameAnalysisView> loadGameAnalysis(storage::Store& store, const GameId& game, const Now& now,
                                          const analysis::game::SetupChoice& choice = {}, const AnalysisProgress& progress = {});

// Analyses the recordings of a game that have not been analysed yet, computing through `reader` (another connection to
// the same data) so that `store` is held only while results are written.
void analyzePending(storage::Store& store, storage::Store& reader, const GameId& game);

// Changes whenever something a game's pages show may have changed (its profile, recordings, findings, experiments,
// inspections, or the day), so that a page with nothing new is kept as it is. Quick.
Result<std::string> gameStamp(storage::Store& store, const GameId& game, const Now& now);

// The numbers a game card shows: the current setup of the game analysis, from stored summaries only (nothing is analysed
// here, so it is quick). Empty when no recording has been analysed yet.
Result<std::optional<analysis::game::Numbers>> currentSetupNumbers(storage::Connection& db, const GameId& game);

// The flow of work through the PC over every recording of the chosen setup, marked with what recurs.
Result<FlowView> loadGameFlow(storage::Store& store, const GameId& game, const Now& now, const analysis::game::SetupChoice& choice = {});

// "Leave out of game analysis" and putting it back.
Status setIncludedInAnalysis(storage::Store& store, const SessionId& session, bool included);

void to_json(nlohmann::json& j, const GameAnalysisView& view);

}  // namespace ludoris::application
