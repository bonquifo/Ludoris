#pragma once
// What the environment observer reads: the display mode under the game's window and the size of the graphics driver's
// shader caches. Behind interfaces so tests can script them; nothing here opens the game or changes anything.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ludoris::capture {

struct DisplayReading {
    int width = 0;
    int height = 0;
    std::uint32_t refreshNumerator = 0;
    std::uint32_t refreshDenominator = 0;
    double refreshHz = 0;
    std::optional<bool> hdr;
    std::optional<double> maxRefreshHz;   // the highest refresh this screen offers at this resolution
    bool operator==(const DisplayReading&) const = default;
};
void to_json(nlohmann::json& j, const DisplayReading& d);

class IDisplaySource {
public:
    virtual ~IDisplaySource() = default;
    // The mode of the display under the game's main window; nullopt when the game has no window or Windows cannot say.
    virtual std::optional<DisplayReading> read(std::uint32_t pid) = 0;
};

// Directory metadata only: no file is opened.
struct CacheMeasure {
    std::string id;                       // nvidia_dx | nvidia_gl | d3d | steam
    std::int64_t files = 0;
    std::int64_t bytes = 0;
    std::int64_t newestUtcMicros = 0;
    bool truncated = false;               // the depth, entry or time limit was reached
};
void to_json(nlohmann::json& j, const CacheMeasure& m);

class IShaderCacheSource {
public:
    virtual ~IShaderCacheSource() = default;
    // Only the folders that exist. `gameExecutable` selects the Steam cache of the game when it lives under steamapps.
    virtual std::vector<CacheMeasure> measure(const std::filesystem::path& gameExecutable) = 0;
};

std::shared_ptr<IDisplaySource> makeSystemDisplaySource();
std::shared_ptr<IShaderCacheSource> makeSystemShaderCacheSource();

// The Steam application id of the game at `executable`, from Steam's own manifests; nullopt when it is not a Steam game.
std::optional<std::string> steamAppId(const std::filesystem::path& executable);
// Measures one folder to depth 2, at most 20,000 entries and 2 seconds.
CacheMeasure measureCacheFolder(const std::string& id, const std::filesystem::path& folder);

}  // namespace ludoris::capture
