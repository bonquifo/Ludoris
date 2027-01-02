#include "library.h"

#include "../inspection/launchers/launcher_catalog.h"

#include "../platform/qpc.h"
#include "../platform/text.h"
#include "format.h"
#include "game_analysis.h"

#include <cmath>
#include <windows.h>

#include <filesystem>
#include <unordered_map>

namespace ludoris::application {

const char* statusText(CardStatus status) {
    switch (status) {
        case CardStatus::ReportReady: return "Report ready";
        case CardStatus::Inspected: return "Files inspected";
        case CardStatus::Added: return "Added";
        case CardStatus::Missing: return "File missing";
        case CardStatus::Archived: return "Reports kept";
    }
    return "Added";
}

Now systemNow() {
    Now now;
    now.utc = UtcMicros(utcNowMicros());
    TIME_ZONE_INFORMATION zone{};
    const DWORD kind = GetTimeZoneInformation(&zone);
    if (kind != TIME_ZONE_ID_INVALID) {
        LONG bias = zone.Bias;
        if (kind == TIME_ZONE_ID_DAYLIGHT) bias += zone.DaylightBias;
        else if (kind == TIME_ZONE_ID_STANDARD) bias += zone.StandardBias;
        now.offsetMinutes = static_cast<int>(-bias);
    }
    return now;
}

std::string initials(const std::string& name) {
    std::string out;
    bool wordStart = true;
    int taken = 0;
    for (std::size_t i = 0; i < name.size() && taken < 2;) {
        const auto lead = static_cast<unsigned char>(name[i]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;   // one UTF-8 character
        if (lead == ' ' || lead == '-' || lead == '_' || lead == ':' || lead == '.') {
            wordStart = true;
        } else if (wordStart) {
            if (lead >= 'a' && lead <= 'z') out.push_back(static_cast<char>(lead - 'a' + 'A'));
            else out.append(name, i, length);
            wordStart = false;
            ++taken;
        }
        i += length;
    }
    return out;
}

std::string settingsText(const nlohmann::json& conditions) {
    if (!conditions.is_object()) return {};
    const auto stated = [&conditions](const char* key) -> const nlohmann::json* {
        const auto it = conditions.find(key);
        if (it == conditions.end() || !it->is_object()) return nullptr;
        const auto value = it->find("value");
        return value == it->end() || value->is_null() ? nullptr : &*value;
    };
    std::string text;
    const auto* width = stated("width");
    const auto* height = stated("height");
    if (width && height && width->is_number_integer() && height->is_number_integer()) {
        const int w = width->get<int>();
        const int h = height->get<int>();
        if (w == 3840 && h == 2160) text = "4K";
        else if (w == 2560 && h == 1440) text = "1440p";
        else if (w == 1920 && h == 1080) text = "1080p";
        else if (w == 1280 && h == 720) text = "720p";
        else text = std::to_string(w) + "\xC3\x97" + std::to_string(h);
    }
    if (const auto* preset = stated("quality_preset"); preset && preset->is_string()) {
        auto name = preset->get<std::string>();
        if (!name.empty()) {
            if (name[0] >= 'a' && name[0] <= 'z') name[0] = static_cast<char>(name[0] - 'a' + 'A');
            if (!text.empty()) text += kDot;
            text += name;
        }
    }
    return text;
}

namespace {

Result<GameCard> makeCard(storage::Connection& db, const storage::DataRoot& root, const storage::GameListItem& item,
                          const Now& now) {
    GameCard card;
    card.id = item.profile.id;
    card.name = item.profile.displayName;
    card.launcherText = inspection::launcherLabel(item.profile.launcher.value_or(""));
    card.titleSource = item.profile.titleSource;
    card.initials = initials(card.name);
    if (item.profile.artworkRelpath) {
        if (auto owned = root.resolveUtf8(*item.profile.artworkRelpath)) card.artworkPath = toUtf8(owned.value().path().native());
    }
    if (item.profile.selectedPath)
        card.executable = toUtf8(std::filesystem::path(fromUtf8(*item.profile.selectedPath)).filename().native());
    // The same numbers as the game page: over every recording of the current setup.
    std::optional<double> shown = item.shownFps;
    card.avgFps = item.avgFps;
    card.onePercentLowFps = item.onePctLowFps;
    LUDORIS_TRY(numbers, currentSetupNumbers(db, item.profile.id));
    if (const auto& current = numbers.value(); current && current->avgFps) {
        card.avgFps = current->avgFps;
        card.onePercentLowFps = current->onePercentLowFps;
        shown = current->shownFps;
    }
    if (card.avgFps && shown && std::abs(*shown - *card.avgFps) > 0.10 * *card.avgFps) card.shownFps = shown;
    card.reportCount = item.reportCount;

    if (item.reportCount > 0) {
        LUDORIS_TRY(rows, storage::sessions::forGame(db, item.profile.id));
        const storage::SessionRow* newest = nullptr;
        for (const auto& row : rows.value()) {
            if (row.state != CaptureState::Completed || row.origin != SessionOrigin::Local || !row.startUtc) continue;
            if (!newest || row.startUtc->value > newest->startUtc->value) newest = &row;
        }
        if (newest) {
            LatestCapture latest;
            latest.session = newest->id;
            latest.startUtc = newest->startUtc;
            latest.when = day(*newest->startUtc, now.utc, now.offsetMinutes);
            latest.length = duration(newest->activeDurationNs);
            latest.settings = settingsText(newest->conditions);
            card.latest = std::move(latest);
        }
    }

    if (item.profile.availability == Availability::Archived) card.status = CardStatus::Archived;
    else if (item.profile.availability == Availability::Missing) card.status = CardStatus::Missing;
    else if (item.reportCount > 0) card.status = CardStatus::ReportReady;
    else if (item.inspected) card.status = CardStatus::Inspected;
    else card.status = CardStatus::Added;
    return card;
}

}  // namespace

Result<LibraryView> loadLibrary(storage::Store& store, const LibraryRequest& request, const Now& now) {
    auto guard = store.lock();
    LibraryView view;
    storage::GameListQuery query;
    query.search = request.search;
    query.sort = request.sort;
    query.filter = request.filter;
    query.pageSize = 200;
    for (;;) {
        LUDORIS_TRY(page, storage::games::list(guard.db(), query));
        for (const auto& item : page.value().items) {
            LUDORIS_TRY(card, makeCard(guard.db(), store.root(), item, now));
            view.games.push_back(std::move(card.value()));
        }
        if (!page.value().nextCursor) break;
        query.cursor = page.value().nextCursor;
    }
    LUDORIS_TRY(all, storage::games::all(guard.db()));
    view.total = static_cast<int>(all.value().size());
    return view;
}

Result<GameCard> loadCard(storage::Store& store, const GameId& id, const Now& now) {
    // Only this game's card: building every card to find one made each opening of a game page wait.
    auto guard = store.lock();
    storage::GameListQuery query;
    query.only = id;
    LUDORIS_TRY(page, storage::games::list(guard.db(), query));
    if (!page.value().items.empty()) return makeCard(guard.db(), store.root(), page.value().items.front(), now);
    return makeError(ErrorCode::NotFound, Subsystem::Storage, "That game is no longer in your library.");
}

}  // namespace ludoris::application
