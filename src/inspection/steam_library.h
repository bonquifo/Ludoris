#pragma once
// Where Steam keeps a game's shader cache, for a game installed under steamapps\common. Reads Steam's small manifest
// files to find the game's id; nothing else.
#include <filesystem>
#include <optional>
#include <string>

namespace ludoris::inspection {

struct SteamGame {
    std::string appId;                          // digits
    std::filesystem::path shaderCacheFolder;    // steamapps\shadercache\<appId>; may not exist
};

// The Steam game an executable belongs to, or none when it is not installed through Steam.
std::optional<SteamGame> steamGameFor(const std::filesystem::path& executable);

}  // namespace ludoris::inspection
