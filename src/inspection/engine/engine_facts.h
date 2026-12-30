#pragma once
// GAME_PAGE_PLAN WP6 A: what a Unity or Unreal game's own files say about how it was built. Read-only and bounded: no
// archive is unpacked, nothing is run, and only recognized names and values are kept, never the surrounding text or a
// file list. Names are those published in the engines' documentation or public source.
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace ludoris::inspection::engine {

struct EngineFact {
    std::string id;          // "scripting", "render_pipeline", "module.niagara", ...
    std::string area;        // build | scripting | rendering | loading | libraries | settings
    std::string value;       // short, at most 64 characters
    std::string sentence;    // what it means, for the player
    std::string how;         // where it was read
    bool observed = true;    // false: inferred (likely)
};

struct EngineFacts {
    std::string engine;                  // unity | unreal; empty when neither was found
    std::string company, product;        // Unity: locate the game's user folder and settings key
    std::string project;                 // Unreal: locates the game's user folder
    std::vector<EngineFact> facts;
    const EngineFact* find(const std::string& id) const;
};

// `program` is the executable the player chose. Never throws; what cannot be read is left out.
EngineFacts readEngineFacts(const std::filesystem::path& program, std::stop_token stop = {});

// Where a Unity game keeps its Data folder, and an Unreal game its project folder, from the program's path.
std::optional<std::filesystem::path> unityDataFolder(const std::filesystem::path& program);
std::optional<std::filesystem::path> unrealProjectFolder(const std::filesystem::path& program);

}  // namespace ludoris::inspection::engine
