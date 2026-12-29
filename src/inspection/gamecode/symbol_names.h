#pragma once
// Names of the game's own functions by address (Unity IL2CPP), so that processor samples from a detailed recording can
// be shown with names. Deeper analysis writes them into Ludoris's cache; nothing is written near the game.
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ludoris::inspection::gamecode {

// Tells one build of a code file from another by its size and change time; empty when the file cannot be looked at.
std::string codeFileKey(const std::filesystem::path& file);

// `names` maps a function's address (relative to the image) to its name. A failure to write only means no names later.
void writeFunctionNames(const std::filesystem::path& cacheDir, const std::string& key,
                        const std::map<std::uint32_t, std::string>& names);

// The names of those addresses that are known.
std::map<std::uint32_t, std::string> readFunctionNames(const std::filesystem::path& cacheDir, const std::string& key,
                                                       const std::vector<std::uint32_t>& addresses);

}  // namespace ludoris::inspection::gamecode
