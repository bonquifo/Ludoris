#pragma once
// What Ludoris may do with one game. Anti-cheat found, or nothing known about the game yet, means careful mode: only
// what reads Windows' own counters and files on disk. Every activity is listed in the user guide.
#include "../capture/capture_service.h"
#include "../domain/uuid.h"
#include "../inspection/protection/anti_cheat.h"
#include "../storage/store.h"

#include <stop_token>
#include <string>
#include <vector>

namespace ludoris::application {

enum class ProtectionStatus { Found, NoneFound, Unknown };
const char* protectionStatusName(ProtectionStatus status);   // found | none_found | unknown

struct ProtectionProduct {
    std::string id;
    std::string label;
    bool inGameFolder = false;   // its files are in the game's folder
    bool startedGame = false;    // its starter program started the game
};

struct GameProtection {
    ProtectionStatus status = ProtectionStatus::Unknown;
    std::vector<ProtectionProduct> products;
    std::string unknownReason;            // set when status is unknown
    bool readoutAllowed = false;          // the player turned the in-game readout on for this game in careful mode
};

GameProtection protectionState(storage::Store& store, const GameId& game,
                               const inspection::AntiCheatCatalog& catalog = inspection::embeddedAntiCheatCatalog());

struct ProtectionPlan {
    bool careful = true;
    bool openThreads = false;
    bool readout = false;
    std::string reason;            // why careful mode applies; empty when it does not
    std::string threadSkipReason;  // recorded with a recording whose threads were not opened
};

// `runningProducts`: anti-cheat programs running at launch; careful for that recording only.
ProtectionPlan planProtection(const GameProtection& state, const std::vector<std::string>& runningProducts = {},
                              const inspection::AntiCheatCatalog& catalog = inspection::embeddedAntiCheatCatalog());

// One or two sentences for the Capture page, the game page and the command line.
std::string protectionText(const ProtectionPlan& plan);

// Whether the game's files were checked with an older list of anti-cheat names than this build's.
bool inspectionOutdated(storage::Store& store, const GameId& game,
                        const inspection::AntiCheatCatalog& catalog = inspection::embeddedAntiCheatCatalog());
// Checks those games' files again (read-only). Returns how many were checked.
int refreshOutdatedInspections(storage::Store& store, std::stop_token stop = {});

// The check made when the recorded game is found, before any sensor starts: one process snapshot. A starter program as
// the game's parent is stored for the game; anti-cheat programs running now count for this recording only.
capture::LaunchVerdict checkGameLaunch(storage::Store& store, const GameId& game, std::uint32_t pid, const SystemListings& listings,
                                       const inspection::AntiCheatCatalog& catalog = inspection::embeddedAntiCheatCatalog());

}  // namespace ludoris::application
