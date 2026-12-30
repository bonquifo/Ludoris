#pragma once
// Known anti-cheat products (anti_cheat_rules.json) and how they are recognized from the outside: files in the game
// folder (the inspection's ac.* rules), service and driver names, running program names and the programs that start a
// game for them. Only names are compared; no anti-cheat process or driver is ever opened.
#include "../../domain/result.h"
#include "../../platform/system_listings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ludoris::inspection {

struct AntiCheatProduct {
    std::string id;
    std::string label;
    std::string ruleId;                    // the inspection rule that finds its files; empty when it ships none
    std::vector<std::string> services;     // exact names, any case
    std::vector<std::string> processes;    // program file names; `*` and `?` allowed
    std::vector<std::string> starters;     // programs that start the game for it
    bool systemWide = false;               // a client installed for the PC, not shipped with one game
};

struct AntiCheatCatalog {
    std::string rulesetVersion;
    std::string minimumInspectionRuleset;  // an older inspection did not look for every product's files
    std::vector<AntiCheatProduct> products;

    const AntiCheatProduct* byId(const std::string& id) const;
    const AntiCheatProduct* byRuleId(const std::string& ruleId) const;
};

Result<AntiCheatCatalog> parseAntiCheatCatalog(const nlohmann::json& document);
const AntiCheatCatalog& embeddedAntiCheatCatalog();

struct InstalledAntiCheatService {
    std::string productId;
    std::string service;
    bool running = false;
};
std::vector<InstalledAntiCheatService> antiCheatServices(const AntiCheatCatalog& catalog, const std::vector<ServiceEntry>& services);

struct LaunchCheck {
    std::vector<std::string> starterProducts;   // the game was started by one of these products' starter programs
    std::vector<std::string> runningProducts;   // one of these products' programs runs now
};
// From one process snapshot. `gamePid` is the recorded process.
LaunchCheck checkLaunch(const AntiCheatCatalog& catalog, const std::vector<ProcessEntry>& processes, std::uint32_t gamePid);

}  // namespace ludoris::inspection
