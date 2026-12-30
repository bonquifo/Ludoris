#pragma once
// GAME_PAGE_PLAN WP7: recent recordings of every game, newest first, a page at a time.
#include "../storage/repositories.h"
#include "../storage/store.h"
#include "library.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct RecentRequest {
    int limit = 50;
    int offset = 0;
    std::optional<GameId> game;
    std::optional<SessionKind> kind;
    std::string search;              // part of the game's title
};

struct RecentRow {
    SessionId session;
    GameId game;
    std::string title;               // the game's title, or "Removed game"
    std::string launcherText;        // empty for a removed game
    std::string artworkPath;
    std::string initials;
    std::string when;                // "Today"
    std::string length;              // "34 min"
    std::string runTitle;            // "4K · High", the player's label or "Recording"
    SessionKind kind = SessionKind::Baseline;
    std::string state;               // "Complete", "Partial", "Failed", "Interrupted"
    bool imported = false;
    bool removedGame = false;
    std::optional<double> avgFps, onePercentLowFps, shownFps;
    std::string topFinding;          // empty when nothing was found
};

struct RecentView {
    std::vector<RecentRow> rows;
    int total = 0;                                          // matching recordings, all pages
    std::vector<std::pair<GameId, std::string>> games;      // for the game filter, by title
};

// Recordings shown that have no stored summaries are analysed first (a writable store).
Result<RecentView> loadRecentSessions(storage::Store& store, const RecentRequest& request, const Now& now);

}  // namespace ludoris::application
