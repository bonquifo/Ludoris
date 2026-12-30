#pragma once
// Gives each game its official title, launcher and cover art from the launchers' local lists, without ever replacing
// what the player chose.
#include "../inspection/launchers/launcher_catalog.h"
#include "../storage/store.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace ludoris::application {

struct IdentitySources {
    std::filesystem::path programData;
    std::shared_ptr<const RegistryReader> registry;
    inspection::LauncherSources launchers() const { return {programData, registry.get()}; }
};
IdentitySources systemIdentitySources();

struct IdentityResult {
    inspection::LauncherMatch match;
    bool titleChanged = false;
    bool artworkChanged = false;
};

// Runs the detectors for one game. `program` overrides the saved path (a game added without remembering it).
Result<IdentityResult> identifyProfile(storage::Store& store, const GameId& game, const IdentitySources& sources,
                                       const std::optional<std::filesystem::path>& program = std::nullopt);

// The games never looked at yet (and launcher art that changed on disk). Returns how many games changed.
Result<int> identifyPending(storage::Store& store, const IdentitySources& sources, std::stop_token stop = {});

// "auto" detects again; "none" or a launcher id is the player's choice and is never replaced.
Status setLauncher(storage::Store& store, const GameId& game, const std::string& choice, const IdentitySources& sources);

// Removes the player's picture; the launcher's cover, when there is one, comes back.
Status removePicture(storage::Store& store, const GameId& game, const IdentitySources& sources);

}  // namespace ludoris::application
