#include "game_page.h"

#include "../inspection/launchers/launcher_catalog.h"
#include "../platform/qpc.h"
#include "../platform/text.h"
#include "../storage/repositories.h"

#include <algorithm>
#include <filesystem>

namespace ludoris::application {

namespace {

std::string nameSourceText(TitleSource source, const std::string& launcherText) {
    switch (source) {
        case TitleSource::Player: return "typed by you";
        case TitleSource::Launcher: return launcherText.empty() ? "from the launcher" : "from " + launcherText;
        case TitleSource::Uninstall: return "from Windows' list of installed programs";
        case TitleSource::Version: return "from the program's file information";
        case TitleSource::Folder: return "from the folder's name";
    }
    return {};
}

}  // namespace

std::string protectionChipText(const GameProtection& state, const ProtectionPlan& plan) {
    if (state.status == ProtectionStatus::Found && !state.products.empty())
        return state.products.front().label + (plan.careful ? " \xC2\xB7 careful mode" : "");
    if (state.status == ProtectionStatus::Unknown) return "Anti-cheat not checked yet \xC2\xB7 careful mode";
    return plan.careful ? "Careful mode" : "No anti-cheat found";
}

Result<GameHeader> loadGameHeader(storage::Store& store, const GameId& game, const Now& now) {
    GameHeader out;
    LUDORIS_TRY(card, loadCard(store, game, now));
    out.card = std::move(card.value());
    const GameProtection state = protectionState(store, game);
    const ProtectionPlan plan = planProtection(state);
    out.careful = plan.careful;
    out.protectionChip = protectionChipText(state, plan);
    return out;
}

Result<GameSettingsTab> loadGameSettingsTab(storage::Store& store, const GameId& game) {
    GameSettingsTab out;
    GameProfile p;
    {
        auto guard = store.lock();
        LUDORIS_TRY(row, storage::games::get(guard.db(), game));
        p = row.value().profile;
    }
    out.name = p.displayName;
    out.launcher = p.launcher.value_or("");
    out.launcherText = inspection::launcherLabel(out.launcher);
    out.nameSource = nameSourceText(p.titleSource, p.launcher && *p.launcher != "none" ? out.launcherText : "");
    if (p.launcherSource == "player") out.launcherSource = "chosen by you";
    else if (p.launcherSource == "found") out.launcherSource = "found on this PC";
    if (p.selectedPath) out.programPath = *p.selectedPath;
    out.rememberPath = p.rememberPath;
    out.missing = p.availability == Availability::Missing;
    out.hasArtwork = p.artworkRelpath.has_value();
    if (p.artworkSource == "player") out.artworkSource = "chosen by you";
    else if (p.artworkSource == "launcher") out.artworkSource = "from the launcher";
    const GameProtection state = protectionState(store, game);
    const ProtectionPlan plan = planProtection(state);
    out.protectionText = protectionText(plan);
    for (const auto& product : state.products) out.products.push_back(product.label);
    out.careful = plan.careful;
    out.readoutAllowed = state.readoutAllowed;
    for (const auto& id : inspection::launcherIds()) out.launchers.emplace_back(id, inspection::launcherLabel(id));
    return out;
}

Status chooseLauncher(storage::Store& store, const GameId& game, const std::string& launcher) {
    const auto& known = inspection::launcherIds();
    if (std::find(known.begin(), known.end(), launcher) == known.end())
        return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "That is not a launcher Ludoris knows.");
    auto guard = store.lock();
    LUDORIS_TRY(row, storage::games::get(guard.db(), game));
    // The store's id belongs to the launcher it came from.
    const auto appId = row.value().profile.launcher == launcher ? row.value().profile.launcherAppId : std::nullopt;
    return storage::games::setLauncher(guard.db(), game, launcher, appId, std::string("player"), UtcMicros(utcNowMicros()));
}

Status allowReadoutInCareful(storage::Store& store, const GameId& game, bool allowed) {
    auto guard = store.lock();
    return storage::games::setReadoutInCareful(guard.db(), game, allowed, UtcMicros(utcNowMicros()));
}

}  // namespace ludoris::application
