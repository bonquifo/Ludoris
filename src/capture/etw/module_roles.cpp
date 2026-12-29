#include "module_roles.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace ludoris::capture::etw {

extern const char* const kModuleRolesJson;

ModuleRoles ModuleRoles::parse(const std::string& json) {
    ModuleRoles out;
    const auto doc = nlohmann::json::parse(json, nullptr, false);
    if (!doc.is_object() || !doc.contains("roles") || !doc.at("roles").is_array()) return out;
    for (const auto& r : doc.at("roles")) {
        if (!r.is_object() || !r.contains("role") || !r.at("role").is_string()) continue;
        Role role;
        role.role = r.at("role").get<std::string>();
        for (const auto& [key, list] : {std::pair{"names", &role.names}, std::pair{"prefixes", &role.prefixes}})
            if (r.contains(key) && r.at(key).is_array())
                for (const auto& n : r.at(key))
                    if (n.is_string() && !n.get_ref<const std::string&>().empty()) list->push_back(n.get<std::string>());
        out.roles_.push_back(std::move(role));
    }
    return out;
}

const ModuleRoles& ModuleRoles::embedded() {
    static const ModuleRoles roles = parse(kModuleRolesJson);
    return roles;
}

std::string ModuleRoles::classify(const std::string& name, bool inGameFolder, bool inWindows) const {
    if (name == "d3d12core.dll" && inGameFolder) return "d3d12_agility";
    for (const auto& r : roles_) {
        if (std::find(r.names.begin(), r.names.end(), name) != r.names.end()) return r.role;
        if (std::any_of(r.prefixes.begin(), r.prefixes.end(), [&](const std::string& p) { return name.rfind(p, 0) == 0; })) return r.role;
    }
    if (inGameFolder) return "game_library";
    return inWindows ? "windows" : "other";
}

}  // namespace ludoris::capture::etw
