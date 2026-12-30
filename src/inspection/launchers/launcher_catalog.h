#pragma once
// Which launcher a game came from and what it is called, from the launchers' own local lists (read-only). Detectors run
// in a fixed order; the first whose install location holds the program wins. When no list names the game, the title
// falls back to the program's ProductName, the install folder, then the program's name.
#include "../../domain/dto/game.h"
#include "../../platform/registry.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::inspection {

struct LauncherSources {
    std::filesystem::path programData;             // Epic's manifests live under it
    const RegistryReader* registry = nullptr;      // Windows' installed-programs list
};

struct LauncherMatch {
    std::string launcher;                 // a launcher id, "none" (standalone installer) or empty (not identified)
    std::string title;                    // never empty for an existing program
    TitleSource titleSource = TitleSource::Folder;
    std::string appId;                    // the store's id, when the list names one
    std::string evidence;                 // what named it, without paths
};

LauncherMatch identifyGame(const std::filesystem::path& executable, const LauncherSources& sources);

// "Steam", "No launcher", or "Launcher not identified" for an empty id.
std::string launcherLabel(const std::string& id);
const std::vector<std::string>& launcherIds();

// Steam's install folders found in the installed-programs list, plus the library holding the game.
std::vector<std::filesystem::path> steamRoots(const std::filesystem::path& executable, const LauncherSources& sources);

struct CoverArt {
    std::filesystem::path file;
    std::string stamp;          // size and modified time, to notice a changed cache file
};
// The portrait cover Steam keeps for a game, in either cache layout; else the largest picture at least 300 px wide.
std::optional<CoverArt> steamCoverArt(const std::vector<std::filesystem::path>& roots, const std::string& appId);

// Width and height of a PNG or JPEG from its header.
std::optional<std::pair<int, int>> imageSize(const std::filesystem::path& file);

}  // namespace ludoris::inspection
