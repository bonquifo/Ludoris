#include "protection_policy.h"

#include "../inspection/inspection_service.h"
#include "../platform/qpc.h"
#include "../storage/repositories.h"

#include <algorithm>
#include <tuple>

namespace ludoris::application {
namespace {

std::tuple<int, int, int> versionOf(const std::string& text) {
    int parts[3] = {0, 0, 0};
    std::size_t at = 0;
    for (int i = 0; i < 3 && at < text.size(); ++i) {
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') parts[i] = parts[i] * 10 + (text[at++] - '0');
        ++at;
    }
    return {parts[0], parts[1], parts[2]};
}

ProtectionProduct& productFor(std::vector<ProtectionProduct>& products, const inspection::AntiCheatProduct& known) {
    for (auto& p : products)
        if (p.id == known.id) return p;
    products.push_back({known.id, known.label, false, false});
    return products.back();
}

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    return out;
}

}  // namespace

const char* protectionStatusName(ProtectionStatus status) {
    switch (status) {
        case ProtectionStatus::Found: return "found";
        case ProtectionStatus::NoneFound: return "none_found";
        case ProtectionStatus::Unknown: return "unknown";
    }
    return "unknown";
}

GameProtection protectionState(storage::Store& store, const GameId& game, const inspection::AntiCheatCatalog& catalog) {
    GameProtection out;
    bool checked = false;
    out.unknownReason = "the game's files have not been checked for anti-cheat";

    inspection::InspectionService inspector(store);
    if (const auto latest = inspector.latest(game); latest && latest.value()) {
        const auto& inspection = *latest.value();
        for (const auto& e : inspection.evidence) {
            if (e.area != EvidenceArea::AntiCheat) continue;
            if (const auto* known = catalog.byRuleId(e.ruleId)) productFor(out.products, *known).inGameFolder = true;
        }
        const auto& facts = inspection.record.facts;
        const bool scanned = facts.contains("folder") && facts["folder"].is_object() && facts["folder"].value("status", "") != "not_collected";
        const std::string ruleset = facts.value("rulesetVersion", std::string());
        if (inspection.record.status == InspectionStatus::Failed || !scanned)
            out.unknownReason = "the game's folder could not be checked for anti-cheat";
        else if (versionOf(ruleset) < versionOf(catalog.minimumInspectionRuleset))
            out.unknownReason = "the game's files were last checked with a shorter list of anti-cheat names";
        else
            checked = true;
    }

    {
        auto guard = store.lock();
        if (const auto rows = storage::protection::forGame(guard.db(), game))
            for (const auto& row : rows.value())
                if (row.source == "launch_parent")
                    if (const auto* known = catalog.byId(row.productId)) productFor(out.products, *known).startedGame = true;
        if (const auto row = storage::games::get(guard.db(), game)) out.readoutAllowed = row.value().profile.readoutInCareful;
    }

    out.status = !out.products.empty() ? ProtectionStatus::Found : checked ? ProtectionStatus::NoneFound : ProtectionStatus::Unknown;
    if (out.status != ProtectionStatus::Unknown) out.unknownReason.clear();
    return out;
}

ProtectionPlan planProtection(const GameProtection& state, const std::vector<std::string>& runningProducts,
                              const inspection::AntiCheatCatalog& catalog) {
    std::vector<std::string> reasons;
    std::vector<std::string> inFolder, starters, running;
    for (const auto& p : state.products) {
        if (p.inGameFolder) inFolder.push_back(p.label);
        if (p.startedGame) starters.push_back(p.label);
    }
    for (const auto& id : runningProducts) {
        const bool already = std::any_of(state.products.begin(), state.products.end(), [&](const auto& p) { return p.id == id; });
        if (const auto* known = catalog.byId(id); known && !already) running.push_back(known->label);
    }
    if (!inFolder.empty()) reasons.push_back(joined(inFolder) + " found in the game folder");
    if (!starters.empty()) reasons.push_back("the game was started by " + joined(starters));
    if (!running.empty()) reasons.push_back(joined(running) + (running.size() == 1 ? " is" : " are") + " running on this PC");
    if (state.status == ProtectionStatus::Unknown) reasons.push_back(state.unknownReason);

    ProtectionPlan plan;
    plan.careful = state.status != ProtectionStatus::NoneFound || !runningProducts.empty();
    plan.openThreads = !plan.careful;
    plan.readout = !plan.careful || state.readoutAllowed;
    if (plan.careful) {
        for (std::size_t i = 0; i < reasons.size(); ++i) plan.reason += (i == 0 ? "" : "; ") + reasons[i];
        plan.threadSkipReason = "anti-cheat (" + plan.reason + ")";
    }
    return plan;
}

bool inspectionOutdated(storage::Store& store, const GameId& game, const inspection::AntiCheatCatalog& catalog) {
    inspection::InspectionService inspector(store);
    const auto latest = inspector.latest(game);
    if (!latest || !latest.value()) return false;   // never inspected: that is for the player to ask for
    return versionOf(latest.value()->record.facts.value("rulesetVersion", std::string())) < versionOf(catalog.minimumInspectionRuleset);
}

int refreshOutdatedInspections(storage::Store& store, std::stop_token stop) {
    std::vector<GameId> games;
    {
        auto guard = store.lock();
        storage::GameListQuery query;
        query.pageSize = 200;
        do {
            const auto page = storage::games::list(guard.db(), query);
            if (!page) return 0;
            for (const auto& item : page.value().items)
                if (item.profile.selectedPath) games.push_back(item.profile.id);
            query.cursor = page.value().nextCursor;
        } while (query.cursor);
    }
    int checked = 0;
    for (const auto& game : games) {
        if (stop.stop_requested()) break;
        if (!inspectionOutdated(store, game)) continue;
        inspection::InspectionService inspector(store);
        if (inspector.inspect(game, {}, stop)) ++checked;
    }
    return checked;
}

capture::LaunchVerdict checkGameLaunch(storage::Store& store, const GameId& game, std::uint32_t pid, const SystemListings& listings,
                                       const inspection::AntiCheatCatalog& catalog) {
    const auto check = inspection::checkLaunch(catalog, listings.processes(), pid);
    if (!check.starterProducts.empty()) {
        auto guard = store.lock();
        for (const auto& id : check.starterProducts)
            (void)storage::protection::record(guard.db(), game, id, "launch_parent", UtcMicros{utcNowMicros()});
    }
    const ProtectionPlan plan = planProtection(protectionState(store, game, catalog), check.runningProducts, catalog);
    capture::LaunchVerdict verdict;
    verdict.threadSkipReason = plan.threadSkipReason;
    verdict.readout = plan.readout;
    for (const auto& id : check.runningProducts)
        if (const auto* known = catalog.byId(id)) verdict.running.push_back(known->label);
    return verdict;
}

std::string protectionText(const ProtectionPlan& plan) {
    if (!plan.careful) return "No anti-cheat was found. Nothing is turned off.";
    return "Careful mode: " + plan.reason + ". Off: thread details" + (plan.readout ? "" : ", in-game readout") + ".";
}

}  // namespace ludoris::application
