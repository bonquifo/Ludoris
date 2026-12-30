#include "recent.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/services/diagnostic_service.h"
#include "../inspection/launchers/launcher_catalog.h"
#include "../platform/text.h"
#include "format.h"
#include "sessions.h"

#include <algorithm>
#include <cwctype>
#include <map>
#include <set>

namespace ludoris::application {

namespace {

std::wstring lowered(const std::string& text) {
    std::wstring out = fromUtf8(text);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

std::optional<double> figure(storage::Connection& db, const SessionId& id, const char* domain, const char* path) {
    auto st = db.prepare("SELECT json_extract(metrics_json, ?) FROM summaries WHERE session_id = ? AND domain = ? AND "
                         "selector = 'session' ORDER BY id DESC LIMIT 1;");
    if (!st) return std::nullopt;
    st.value().bind(1, std::string(path)).bind(2, id.toString()).bind(3, std::string(domain));
    const auto row = st.value().step();
    if (!row || !row.value()) return std::nullopt;
    return st.value().optF64(0);
}

std::string stateText(const storage::SessionRow& s) {
    if (s.state == CaptureState::Failed) return "Failed";
    if (s.state == CaptureState::Interrupted) return "Interrupted";
    return s.completeness == "partial" ? "Partial" : "Complete";
}

// The most severe triggered finding, then the surest.
std::string topFinding(storage::Store& store, const SessionId& id) {
    const auto findings = analysis::DiagnosticService(store).findings(id);
    if (!findings || !findings.value().is_array()) return {};
    const auto rank = [](const std::string& value) {
        return value == "critical" ? 4 : value == "high" ? 3 : value == "medium" ? 2 : value == "low" ? 1 : 0;
    };
    std::string best;
    int bestRank = -1;
    for (const auto& f : findings.value()) {
        if (!f.is_object() || f.value("state", "") != "triggered") continue;
        const int score = rank(f.value("severity", "")) * 10 + rank(f.value("confidence", ""));
        if (score > bestRank) {
            bestRank = score;
            best = f.value("title", "");
        }
    }
    return best;
}

}  // namespace

Result<RecentView> loadRecentSessions(storage::Store& store, const RecentRequest& request, const Now& now) {
    RecentView out;
    struct Entry {
        storage::SessionRow session;
        std::int64_t start = 0;
        const storage::GameRow* game = nullptr;
    };
    std::vector<storage::GameRow> games;
    std::vector<Entry> entries;
    {
        auto guard = store.lock();
        auto& db = guard.db();
        LUDORIS_TRY(all, storage::games::all(db));
        games = std::move(all.value());
        const std::wstring wanted = lowered(request.search);
        for (const auto& g : games) {
            const bool removed = g.profile.availability == Availability::Archived;
            const std::string title = removed ? "Removed game" : g.profile.displayName;
            LUDORIS_TRY(sessions, storage::sessions::forGame(db, g.profile.id));
            bool any = false;
            for (auto& s : sessions.value()) {
                if (s.state != CaptureState::Completed && s.state != CaptureState::Failed && s.state != CaptureState::Interrupted)
                    continue;
                any = true;
                if (request.game && g.profile.id != *request.game) continue;
                if (request.kind && s.kind != *request.kind) continue;
                if (!wanted.empty() && lowered(title).find(wanted) == std::wstring::npos) continue;
                const std::int64_t start = s.startUtc ? s.startUtc->value : s.createdUtc.value;
                entries.push_back({std::move(s), start, &g});
            }
            if (any) out.games.emplace_back(g.profile.id, title);
        }
    }
    std::sort(out.games.begin(), out.games.end(), [](const auto& a, const auto& b) { return lowered(a.second) < lowered(b.second); });
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.start != b.start ? a.start > b.start : a.session.id.toString() < b.session.id.toString();
    });
    out.total = static_cast<int>(entries.size());
    const auto first = static_cast<std::size_t>(std::clamp(request.offset, 0, out.total));
    const auto last = std::min(entries.size(), first + static_cast<std::size_t>(std::max(request.limit, 0)));

    for (std::size_t i = first; i < last; ++i) {
        const Entry& e = entries[i];
        const storage::SessionRow& s = e.session;
        const bool analysable = s.state == CaptureState::Completed && s.origin == SessionOrigin::Local;
        // One that cannot be analysed is still listed, without figures.
        if (analysable && !store.readOnly()) (void)analysis::ensureAnalyzed(store, s.id);
        RecentRow row;
        row.session = s.id;
        row.game = e.game->profile.id;
        row.removedGame = e.game->profile.availability == Availability::Archived;
        row.title = row.removedGame ? "Removed game" : e.game->profile.displayName;
        if (!row.removedGame) {
            row.launcherText = inspection::launcherLabel(e.game->profile.launcher.value_or(""));
            if (e.game->profile.artworkRelpath)
                if (auto owned = store.root().resolveUtf8(*e.game->profile.artworkRelpath))
                    row.artworkPath = toUtf8(owned.value().path().native());
        }
        row.initials = initials(row.title);
        row.when = day(UtcMicros(e.start), now.utc, now.offsetMinutes);
        row.length = duration(s.activeDurationNs);
        row.runTitle = runTitle(storedConditions(s.conditions), s.label);
        row.kind = s.kind;
        row.state = stateText(s);
        row.imported = s.origin == SessionOrigin::Imported;
        {
            auto guard = store.lock();
            auto& db = guard.db();
            for (const char* domain : {"app_frame", "app_present"}) {
                row.avgFps = figure(db, s.id, domain, "$.avgFps");
                if (!row.avgFps) continue;
                row.onePercentLowFps = figure(db, s.id, domain, "$.onePercentLowFps");
                break;
            }
            const auto shown = figure(db, s.id, "displayed", "$.avgFps");
            if (shown && row.avgFps && std::abs(*shown - *row.avgFps) > 0.10 * *row.avgFps) row.shownFps = shown;
        }
        if (analysable) row.topFinding = topFinding(store, s.id);
        out.rows.push_back(std::move(row));
    }
    return out;
}

}  // namespace ludoris::application
