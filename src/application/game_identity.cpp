#include "game_identity.h"

#include "../platform/qpc.h"
#include "../platform/text.h"
#include "../storage/profile_service.h"
#include "../storage/repositories.h"

#include <windows.h>

#include <shlobj.h>

#include <algorithm>

namespace ludoris::application {
namespace {

namespace fs = std::filesystem;

Result<GameProfile> profileOf(storage::Store& store, const GameId& id) {
    auto g = store.lock();
    LUDORIS_TRY(row, storage::games::get(g.db(), id));
    return row.value().profile;
}

UtcMicros nowUtc() { return UtcMicros(utcNowMicros()); }

// Copies the launcher's cached cover unless the player chose a picture or the copy is already this file.
bool refreshArtwork(storage::Store& store, const GameProfile& profile, const std::string& launcher, const std::string& appId,
                    const fs::path& program, const IdentitySources& sources) {
    if (launcher != "steam" || profile.artworkSource == "player") return false;
    const auto art = inspection::steamCoverArt(inspection::steamRoots(program, sources.launchers()), appId);
    if (!art || (profile.artworkRelpath && profile.artworkStamp == art->stamp)) return false;
    storage::ProfileService profiles(store);
    return profiles.setArtwork(profile.id, art->file, "launcher", art->stamp).ok();   // too large or broken: left as it is
}

}  // namespace

IdentitySources systemIdentitySources() {
    IdentitySources s;
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, KF_FLAG_DONT_VERIFY, nullptr, &path))) s.programData = path;
    CoTaskMemFree(path);
    s.registry = windowsRegistry();
    return s;
}

Result<IdentityResult> identifyProfile(storage::Store& store, const GameId& game, const IdentitySources& sources,
                                       const std::optional<fs::path>& program) {
    LUDORIS_TRY(profile, profileOf(store, game));
    auto& p = profile.value();
    fs::path exe = program.value_or(p.selectedPath ? pathFromUtf8(*p.selectedPath) : fs::path());
    std::error_code ec;
    if (exe.empty() || !fs::is_regular_file(exe, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "The game's program file is not available.");

    IdentityResult out;
    out.match = inspection::identifyGame(exe, sources.launchers());
    const auto& m = out.match;
    {
        auto g = store.lock();
        if (p.launcherSource != "player") {
            const bool found = !m.launcher.empty();
            LUDORIS_CHECK(storage::games::setLauncher(g.db(), game, found ? std::optional(m.launcher) : std::nullopt,
                                                      m.appId.empty() ? std::nullopt : std::optional(m.appId),
                                                      std::string(found ? "found" : "none"), nowUtc()));
        }
        if (p.titleSource != TitleSource::Player && !m.title.empty() &&
            (m.title != p.displayName || m.titleSource != p.titleSource)) {
            out.titleChanged = m.title != p.displayName;
            LUDORIS_CHECK(storage::games::rename(g.db(), game, m.title, m.titleSource, nowUtc()));
        }
    }
    LUDORIS_TRY(updated, profileOf(store, game));
    out.artworkChanged = refreshArtwork(store, updated.value(), m.launcher, m.appId, exe, sources);
    return out;
}

Result<int> identifyPending(storage::Store& store, const IdentitySources& sources, std::stop_token stop) {
    std::vector<GameProfile> games;
    {
        auto g = store.lock();
        LUDORIS_TRY(rows, storage::games::all(g.db()));
        for (auto& row : rows.value())
            if (row.profile.selectedPath && row.profile.availability != Availability::Archived) games.push_back(row.profile);
    }
    int changed = 0;
    for (const auto& profile : games) {
        if (stop.stop_requested()) break;
        if (!profile.launcherSource) {
            if (const auto r = identifyProfile(store, profile.id, sources)) ++changed;
        } else if (profile.launcher == "steam" && profile.launcherAppId) {
            if (refreshArtwork(store, profile, *profile.launcher, *profile.launcherAppId, pathFromUtf8(*profile.selectedPath),
                               sources))
                ++changed;
        }
    }
    return changed;
}

Status setLauncher(storage::Store& store, const GameId& game, const std::string& choice, const IdentitySources& sources) {
    if (choice == "auto") {
        {
            auto g = store.lock();
            LUDORIS_CHECK(storage::games::setLauncher(g.db(), game, std::nullopt, std::nullopt, std::nullopt, nowUtc()));
        }
        const auto found = identifyProfile(store, game, sources);
        if (!found) return found.error();
        return Ok();
    }
    const auto& ids = inspection::launcherIds();
    if (std::find(ids.begin(), ids.end(), choice) == ids.end())
        return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "That launcher is not known.", choice);
    auto g = store.lock();
    return storage::games::setLauncher(g.db(), game, choice, std::nullopt, std::string("player"), nowUtc());
}

Status removePicture(storage::Store& store, const GameId& game, const IdentitySources& sources) {
    storage::ProfileService profiles(store);
    const auto cleared = profiles.clearArtwork(game);
    if (!cleared) return cleared.error();
    const GameProfile& p = cleared.value();
    if (p.launcher && p.launcherAppId && p.selectedPath)
        (void)refreshArtwork(store, p, *p.launcher, *p.launcherAppId, pathFromUtf8(*p.selectedPath), sources);
    return Ok();
}

}  // namespace ludoris::application
