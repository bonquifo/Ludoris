#pragma once
// What a loaded library is for (module_roles.json, embedded). Only its base name and where it came from are looked at.
#include <string>
#include <utility>
#include <vector>

namespace ludoris::capture::etw {

class ModuleRoles {
public:
    // The table built into the program; an unreadable table gives only the location-based roles.
    static const ModuleRoles& embedded();
    static ModuleRoles parse(const std::string& json);

    // `name` is a lower-case base name. A table match wins; else "game_library" for a file in the game folder,
    // "windows" for one in the Windows folder, else "other". The Agility SDK is Direct3D 12's core shipped with a game.
    std::string classify(const std::string& name, bool inGameFolder, bool inWindows) const;

private:
    struct Role {
        std::string role;
        std::vector<std::string> names, prefixes;
    };
    std::vector<Role> roles_;
};

}  // namespace ludoris::capture::etw
