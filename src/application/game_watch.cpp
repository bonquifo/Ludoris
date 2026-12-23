#include "game_watch.h"

#include "../platform/text.h"
#include "../storage/profile_service.h"

#include <windows.h>

#include <algorithm>
#include <map>

namespace ludoris::application {
namespace {

// Windows paths and names compare without regard to case.
bool sameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

}  // namespace

Result<std::vector<WatchedGame>> watchedGames(storage::Store& store) {
    std::vector<WatchedGame> out;
    storage::ProfileService profiles(store);
    storage::GameListQuery query;
    query.pageSize = 200;
    for (;;) {
        LUDORIS_TRY(page, profiles.list(query));
        for (const auto& item : page.value().items) {
            const GameProfile& p = item.profile;
            if (p.availability == Availability::Archived || !p.selectedPath || !p.selectedFileId) continue;
            out.push_back({p.id, p.displayName, pathFromUtf8(*p.selectedPath), *p.selectedFileId});
        }
        if (!page.value().nextCursor) return out;
        query.cursor = page.value().nextCursor;
    }
}

GameWatch::GameWatch(std::unique_ptr<capture::IProcessSystem> system) : system_(std::move(system)) {}

void GameWatch::markHandled(std::uint32_t pid, std::int64_t creationFiletime) { handled_.insert({pid, creationFiletime}); }

std::optional<RunningGame> GameWatch::scan(const std::vector<WatchedGame>& games) {
    if (games.empty()) return std::nullopt;
    const std::vector<std::uint32_t> running = system_->enumerate();
    // Forget processes that have ended, so the set stays as small as what is running.
    std::erase_if(handled_, [&](const auto& entry) {
        return std::find(running.begin(), running.end(), entry.first) == running.end();
    });

    struct Match {
        const WatchedGame* game = nullptr;
        std::uint32_t pid = 0;
        std::int64_t creation = 0;
        bool updated = false;
    };
    std::vector<Match> matches;
    for (const std::uint32_t pid : running) {
        if (pid == 0 || pid == 4) continue;
        const auto info = system_->inspect(pid);
        if (!info || info.value().exited) continue;
        if (handled_.contains({pid, info.value().creationFiletime})) continue;
        const std::wstring name = info.value().imagePath.filename().wstring();
        std::optional<std::string> fileId;   // read once, and only for a process whose name matches a game
        for (const auto& game : games) {
            if (!sameText(name, game.program.filename().wstring())) continue;
            if (!fileId) {
                const auto id = system_->imageFileId(info.value().imagePath);
                if (!id) break;   // the file cannot be examined: it cannot be shown to be the game
                fileId = id.value();
            }
            const bool sameFile = *fileId == game.fileId;
            if (!sameFile && !sameText(info.value().imagePath.wstring(), game.program.wstring())) continue;
            matches.push_back({&game, pid, info.value().creationFiletime, !sameFile});
            break;
        }
    }
    if (matches.empty()) return std::nullopt;

    const Match& first = matches.front();
    for (const auto& m : matches)
        if (m.game == first.game) markHandled(m.pid, m.creation);
    return RunningGame{first.game->id, first.game->name, first.pid, first.updated};
}

}  // namespace ludoris::application
