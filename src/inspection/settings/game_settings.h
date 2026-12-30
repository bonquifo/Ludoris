#pragma once
// Finds and reads a game's own settings, read-only, from known engine locations, a small table of known games, and a
// file the player chose. Only recognized keys and values are returned. Nothing is written, anywhere.
#include "settings_snapshot.h"
#include "../../domain/result.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::inspection::settings {

// Where to look. Tests point every root at their own folders and registry keys.
struct SettingsRoots {
    std::filesystem::path documents;
    std::filesystem::path savedGames;
    std::filesystem::path localAppData;
    std::filesystem::path roamingAppData;
    std::filesystem::path localAppDataLow;
    HKEY userRoot = HKEY_CURRENT_USER;
    std::wstring userPrefix;       // put before "Software\..."; empty for the real registry
    HKEY machineRoot = HKEY_LOCAL_MACHINE;
    std::wstring machinePrefix;    // put before "SYSTEM\..."; empty for the real registry
    // The active power plan's identifier, lower case without braces; empty function = not asked.
    std::function<std::optional<std::string>()> powerPlanId;
};
SettingsRoots currentUserRoots();

struct GameSettingsRequest {
    std::filesystem::path executable;
    std::optional<std::filesystem::path> chosenFile;   // the player's "Choose settings file"
    std::optional<std::filesystem::path> foundFile;    // one locateSettingsFile returned, now or earlier
};

enum class LocationRoot { Documents, SavedGames, LocalAppData };
struct TableFile {
    LocationRoot root = LocationRoot::Documents;
    std::string path;     // relative, forward slashes, no ".."
    std::string format;   // "ini", "json" or "xml"
};
struct TableEntry {
    std::string id;
    std::vector<std::string> exeNames;   // lower case
    std::vector<TableFile> files;
};
// Rejects an unknown schema, an unknown root or format, and paths that are absolute or contain "..".
Result<std::vector<TableEntry>> parseLocationTable(const nlohmann::json& document);
const std::vector<TableEntry>& embeddedLocationTable();

// The Unreal project of an executable (…\Project\Binaries\Win64\Project-Win64-Shipping.exe, or a launcher beside such a
// folder). Empty when it is not one.
std::string unrealProjectName(const std::filesystem::path& executable);
// Company and product from <stem>_Data\app.info; empty when the game is not a Unity build.
std::optional<std::pair<std::string, std::string>> unityCompanyProduct(const std::filesystem::path& executable);

// For a game no reader above knows: the settings file in a folder named after the game (its install folder or program)
// under Documents, Saved Games or AppData. Only a file with several recognized graphics settings counts. Reads only.
std::optional<std::filesystem::path> locateSettingsFile(const std::filesystem::path& executable, const SettingsRoots& roots);

std::vector<GameSettingsFile> readGameSettings(const GameSettingsRequest& request, const SettingsRoots& roots);

}  // namespace ludoris::inspection::settings
