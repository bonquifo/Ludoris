#pragma once
// GAME_PAGE_PLAN WP7: the game page's header and settings tab, assembled from the stored profile and the protection plan.
#include "library.h"
#include "protection_policy.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct GameHeader {
    GameCard card;
    std::string protectionChip;     // "No anti-cheat found", "Easy Anti-Cheat · careful mode", ...
    bool careful = false;
};

struct GameSettingsTab {
    std::string name;
    std::string nameSource;         // "from Steam", "typed by you", "from the folder's name"
    std::string launcher;           // launcher id; empty when not identified
    std::string launcherText;
    std::string launcherSource;     // "found in Steam's files", "chosen by you", ""
    std::string programPath;        // empty when not saved
    bool rememberPath = false;
    bool missing = false;
    bool hasArtwork = false;
    std::string artworkSource;      // "chosen by you", "from the launcher", ""
    std::string protectionText;     // what Ludoris does and does not do with this game
    std::vector<std::string> products;   // the anti-cheat found, by name
    bool careful = false;
    bool readoutAllowed = false;    // the player's choice for a game in careful mode
    std::vector<std::pair<std::string, std::string>> launchers;   // id, label: what the player may choose
};

Result<GameHeader> loadGameHeader(storage::Store& store, const GameId& game, const Now& now);
Result<GameSettingsTab> loadGameSettingsTab(storage::Store& store, const GameId& game);

// The player's own answer, which is kept over anything found later. `launcher` is an id from the tab's list.
Status chooseLauncher(storage::Store& store, const GameId& game, const std::string& launcher);
Status allowReadoutInCareful(storage::Store& store, const GameId& game, bool allowed);

// The chip's text for a protection state and plan.
std::string protectionChipText(const GameProtection& state, const ProtectionPlan& plan);

}  // namespace ludoris::application
