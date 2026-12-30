// Recent sessions of every game and the game page's header and settings (GAME_PAGE_PLAN WP7), over SYNTHETIC rows in temp
// stores. No frames were recorded: figures are absent, as for a recording that could not be analysed.
#include "application/game_page.h"
#include "application/recent.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

struct World {
    ludoris::testing::TempDir dir{"recent"};
    std::unique_ptr<Store> store;
    int games = 0;

    World() { store = std::move(Store::open(dir.path() / "data")).value(); }

    GameId game(const std::string& name, Availability availability = Availability::Available) {
        auto g = store->lock();
        GameRow row;
        row.profile.id = newId<GameTag>();
        row.profile.displayName = name;
        row.profile.availability = availability;
        row.profile.launcher = "steam";
        row.profile.launcherSource = "found";
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(1);
        row.pathIdentity = std::string(63, 'a') + std::to_string(games++);
        EXPECT_TRUE(games::insert(g.db(), row).ok());
        return row.profile.id;
    }
    // `day`: larger is newer.
    SessionId session(const GameId& game, int day, CaptureState state = CaptureState::Completed,
                      SessionKind kind = SessionKind::Baseline, SessionOrigin origin = SessionOrigin::Imported) {
        auto g = store->lock();
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = state;
        s.kind = kind;
        s.origin = origin;
        s.completeness = "complete";
        s.startUtc = UtcMicros(1'000'000LL * 86400 * day);
        s.createdUtc = s.updatedUtc = UtcMicros(1);
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        return s.id;
    }
};

Now later() { return Now{UtcMicros(1'000'000LL * 86400 * 100), 0}; }

TEST(RecentSessions, NewestFirstAcrossGamesAndAPageAtATime) {
    World w;
    const auto a = w.game("Alpha"), b = w.game("Beta");
    const auto first = w.session(a, 1), third = w.session(a, 3);
    const auto second = w.session(b, 2), fourth = w.session(b, 4, CaptureState::Failed);
    (void)w.session(b, 5, CaptureState::Canceled);   // nothing to show

    const auto all = loadRecentSessions(*w.store, {}, later());
    ASSERT_TRUE(all);
    ASSERT_EQ(all.value().total, 4);
    ASSERT_EQ(all.value().rows.size(), 4u);
    EXPECT_EQ(all.value().rows[0].session, fourth);
    EXPECT_EQ(all.value().rows[0].state, "Failed");
    EXPECT_EQ(all.value().rows[1].session, third);
    EXPECT_EQ(all.value().rows[2].session, second);
    EXPECT_EQ(all.value().rows[3].session, first);
    EXPECT_EQ(all.value().rows[1].title, "Alpha");
    EXPECT_EQ(all.value().rows[1].launcherText, "Steam");
    EXPECT_FALSE(all.value().rows[1].avgFps);
    ASSERT_EQ(all.value().games.size(), 2u);
    EXPECT_EQ(all.value().games[0].second, "Alpha");

    RecentRequest page;
    page.limit = 2;
    page.offset = 2;
    const auto rest = loadRecentSessions(*w.store, page, later());
    ASSERT_TRUE(rest);
    EXPECT_EQ(rest.value().total, 4);
    ASSERT_EQ(rest.value().rows.size(), 2u);
    EXPECT_EQ(rest.value().rows[0].session, second);
}

TEST(RecentSessions, FiltersByGameKindAndTitle) {
    World w;
    const auto a = w.game("Path of Fire"), b = w.game("Quiet Harbour");
    (void)w.session(a, 1);
    (void)w.session(a, 2, CaptureState::Completed, SessionKind::Detailed);
    (void)w.session(b, 3);

    RecentRequest request;
    request.game = a;
    EXPECT_EQ(loadRecentSessions(*w.store, request, later()).value().total, 2);
    request.kind = SessionKind::Detailed;
    EXPECT_EQ(loadRecentSessions(*w.store, request, later()).value().total, 1);
    request = {};
    request.search = "harb";
    const auto found = loadRecentSessions(*w.store, request, later());
    ASSERT_EQ(found.value().total, 1);
    EXPECT_EQ(found.value().rows[0].title, "Quiet Harbour");
}

TEST(RecentSessions, ARemovedGamesRecordingsAreKeptUnderRemovedGame) {
    World w;
    const auto gone = w.game("Old One", Availability::Archived);
    (void)w.session(gone, 1);
    const auto view = loadRecentSessions(*w.store, {}, later());
    ASSERT_TRUE(view);
    ASSERT_EQ(view.value().rows.size(), 1u);
    EXPECT_EQ(view.value().rows[0].title, "Removed game");
    EXPECT_TRUE(view.value().rows[0].removedGame);
    EXPECT_TRUE(view.value().rows[0].launcherText.empty());
    EXPECT_TRUE(view.value().rows[0].imported);
}

TEST(GamePageData, TheHeaderSaysCarefulUntilTheFilesWereChecked) {
    World w;
    const auto a = w.game("Alpha");
    const auto header = loadGameHeader(*w.store, a, later());
    ASSERT_TRUE(header);
    EXPECT_TRUE(header.value().careful);
    EXPECT_EQ(header.value().protectionChip, "Anti-cheat not checked yet \xC2\xB7 careful mode");
    EXPECT_EQ(header.value().card.name, "Alpha");
}

TEST(GamePageData, ThePlayersLauncherAndReadoutChoicesAreKept) {
    World w;
    const auto a = w.game("Alpha");
    ASSERT_TRUE(chooseLauncher(*w.store, a, "gog").ok());
    EXPECT_FALSE(chooseLauncher(*w.store, a, "made_up").ok());
    ASSERT_TRUE(allowReadoutInCareful(*w.store, a, true).ok());
    const auto tab = loadGameSettingsTab(*w.store, a);
    ASSERT_TRUE(tab);
    EXPECT_EQ(tab.value().launcher, "gog");
    EXPECT_EQ(tab.value().launcherText, "GOG");
    EXPECT_EQ(tab.value().launcherSource, "chosen by you");
    EXPECT_TRUE(tab.value().readoutAllowed);
    EXPECT_FALSE(tab.value().launchers.empty());
    EXPECT_FALSE(tab.value().protectionText.empty());
}

}  // namespace
