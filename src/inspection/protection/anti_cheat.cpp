#include "anti_cheat.h"

#include "../../platform/text.h"
#include "../rules.h"

#include <algorithm>

namespace ludoris::inspection {

extern const char* const kEmbeddedAntiCheatRulesJson;

const AntiCheatProduct* AntiCheatCatalog::byId(const std::string& id) const {
    for (const auto& p : products)
        if (p.id == id) return &p;
    return nullptr;
}

const AntiCheatProduct* AntiCheatCatalog::byRuleId(const std::string& ruleId) const {
    for (const auto& p : products)
        if (!p.ruleId.empty() && p.ruleId == ruleId) return &p;
    return nullptr;
}

Result<AntiCheatCatalog> parseAntiCheatCatalog(const nlohmann::json& document) {
    const auto invalid = [](const std::string& detail) {
        return makeError(ErrorCode::ParseError, Subsystem::Inspection, "The anti-cheat list is not valid.", detail);
    };
    if (!document.is_object() || document.value("schema", "") != "ludoris.anti_cheat_rules/1.0") return invalid("unknown schema");
    AntiCheatCatalog out;
    try {
        out.rulesetVersion = document.at("rulesetVersion").get<std::string>();
        out.minimumInspectionRuleset = document.at("minimumInspectionRuleset").get<std::string>();
        for (const auto& item : document.at("products")) {
            AntiCheatProduct p;
            p.id = item.at("id").get<std::string>();
            p.label = item.at("label").get<std::string>();
            p.ruleId = item.value("ruleId", "");
            p.services = item.value("services", std::vector<std::string>{});
            p.processes = item.value("processes", std::vector<std::string>{});
            p.starters = item.value("starters", std::vector<std::string>{});
            p.systemWide = item.value("systemWide", false);
            if (p.id.empty() || p.label.empty()) return invalid("a product without an id or a label");
            if (out.byId(p.id)) return invalid("two products named " + p.id);
            if (item.value("sources", std::vector<std::string>{}).empty()) return invalid(p.id + " names no source");
            out.products.push_back(std::move(p));
        }
    } catch (const nlohmann::json::exception& e) {
        return invalid(e.what());
    }
    return out;
}

const AntiCheatCatalog& embeddedAntiCheatCatalog() {
    static const AntiCheatCatalog catalog = [] {
        auto parsed = parseAntiCheatCatalog(nlohmann::json::parse(kEmbeddedAntiCheatRulesJson, nullptr, false));
        return parsed ? std::move(parsed.value()) : AntiCheatCatalog{};
    }();
    return catalog;
}

std::vector<InstalledAntiCheatService> antiCheatServices(const AntiCheatCatalog& catalog, const std::vector<ServiceEntry>& services) {
    std::vector<InstalledAntiCheatService> out;
    for (const auto& entry : services) {
        const std::string name = toUtf8(entry.name);
        for (const auto& p : catalog.products)
            for (const auto& known : p.services)
                if (globMatch(known, name)) out.push_back({p.id, name, entry.running});
    }
    return out;
}

LaunchCheck checkLaunch(const AntiCheatCatalog& catalog, const std::vector<ProcessEntry>& processes, std::uint32_t gamePid) {
    LaunchCheck out;
    std::uint32_t parentPid = 0;
    for (const auto& process : processes)
        if (process.pid == gamePid) parentPid = process.parentPid;
    const auto add = [](std::vector<std::string>& list, const std::string& id) {
        if (std::find(list.begin(), list.end(), id) == list.end()) list.push_back(id);
    };
    for (const auto& process : processes) {
        const std::string name = toUtf8(process.name);
        for (const auto& p : catalog.products) {
            for (const auto& known : p.processes)
                if (process.pid != gamePid && globMatch(known, name)) add(out.runningProducts, p.id);
            if (parentPid == 0 || process.pid != parentPid) continue;
            for (const auto& known : p.starters)
                if (globMatch(known, name)) add(out.starterProducts, p.id);
        }
    }
    return out;
}

}  // namespace ludoris::inspection
