#pragma once
// The game library screens (grid, list, drawer): display text assembled from stored profiles and sessions.
#include "../storage/repositories.h"
#include "../storage/store.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::application {

// Archived: the player removed the game but kept its reports.
enum class CardStatus { ReportReady, Inspected, Added, Missing, Archived };
const char* statusText(CardStatus status);

struct LatestCapture {
    SessionId session;
    std::optional<UtcMicros> startUtc;
    std::string when;        // "Today"
    std::string length;      // "12 min"
    std::string settings;    // "4K · High"; empty when the player stated neither
};

struct GameCard {
    GameId id;
    std::string name;
    std::string launcherText;             // "Steam", "No launcher" or "Launcher not identified"
    TitleSource titleSource = TitleSource::Folder;
    std::string initials;                 // shown when there is no artwork
    std::string artworkPath;              // absolute; empty when the player chose none
    std::string executable;               // file name; empty when the path was not saved
    std::optional<LatestCapture> latest;  // newest completed recording made on this machine
    // From the newest analysed baseline recording; absent means no data and is drawn as a dash.
    std::optional<double> avgFps;
    std::optional<double> onePercentLowFps;
    // Only when frames shown on screen differ from frames drawn by more than 10 %.
    std::optional<double> shownFps;
    int reportCount = 0;
    CardStatus status = CardStatus::Added;
};

struct LibraryRequest {
    std::string search;
    GameSort sort = GameSort::RecentActivity;
    GameFilter filter = GameFilter::All;
};

struct LibraryView {
    std::vector<GameCard> games;    // every match, in display order
    int total = 0;                  // games in the library; 0 means nothing was ever added (differs from "no matches")
};

struct Now {
    UtcMicros utc;
    int offsetMinutes = 0;          // local time minus UTC
};
Now systemNow();

std::string initials(const std::string& name);
// "4K · High" from the stored conditions JSON.
std::string settingsText(const nlohmann::json& conditions);

Result<LibraryView> loadLibrary(storage::Store& store, const LibraryRequest& request, const Now& now);
// One card, also when the current search or filter hides it (the drawer keeps its game).
Result<GameCard> loadCard(storage::Store& store, const GameId& id, const Now& now);

}  // namespace ludoris::application
