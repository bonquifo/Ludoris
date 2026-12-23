// Library view models over seeded rows. Every number here is test input, not a measurement.
#include "application/format.h"
#include "application/library.h"
#include "platform/text.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

constexpr std::int64_t kDayUs = 86'400'000'000;
const Now kNow{UtcMicros(20'000 * kDayUs + kDayUs / 2), 0};

struct LibraryTest : ::testing::Test {
    ludoris::testing::TempDir temp{"app-library"};
    std::unique_ptr<Store> store = Store::open(temp.path()).value();

    GameId addGame(const std::string& name, const std::optional<std::string>& path, Availability a = Availability::Available) {
        GameRow row;
        row.profile.id = newId<GameTag>();
        row.profile.displayName = name;
        row.profile.selectedPath = path;
        row.profile.rememberPath = path.has_value();
        row.profile.availability = a;
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(++created);
        row.pathIdentity = (row.profile.id.toString() + std::string(64, '0')).substr(0, 64);
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), row).ok());
        return row.profile.id;
    }

    void addSession(const GameId& game, std::int64_t startUs, std::int64_t activeNs, const nlohmann::json& conditions) {
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = CaptureState::Completed;
        s.startUtc = UtcMicros(startUs);
        s.activeDurationNs = activeNs;
        s.conditions = conditions;
        s.createdUtc = s.updatedUtc = UtcMicros(1);
        auto g = store->lock();
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
    }

    std::int64_t created = 0;
};

nlohmann::json stated(int width, int height, const std::string& preset) {
    return {{"width", {{"value", width}, {"source", "manual"}}},
            {"height", {{"value", height}, {"source", "manual"}}},
            {"quality_preset", {{"value", preset}, {"source", "manual"}}}};
}

TEST(FormatTest, MissingValuesAreADashNeverZero) {
    EXPECT_EQ(number(std::nullopt), kDash);
    EXPECT_EQ(number(Measured<double>{}), kDash);
    EXPECT_EQ(number(0.0), "0.0");
    EXPECT_EQ(duration(std::nullopt), kDash);
    EXPECT_EQ(bytes(std::nullopt), kDash);
}

TEST(FormatTest, NumbersDurationsClockAndSizes) {
    EXPECT_EQ(number(6000.0, 0), "6,000");
    EXPECT_EQ(number(-1234567.25, 1), "-1,234,567.2");
    EXPECT_EQ(number(999.0, 0), "999");
    EXPECT_EQ(duration(45'000'000'000), "45 s");
    EXPECT_EQ(duration(720'000'000'000), "12 min");
    EXPECT_EQ(duration(3'900'000'000'000), "1 h 05 min");
    EXPECT_EQ(application::clock(434.0), "07:14");
    EXPECT_EQ(application::clock(4034.0), "1:07:14");
    EXPECT_EQ(bytes(12LL << 30), "12 GB");
    EXPECT_EQ(bytes(3LL << 39), "1.5 TB");
}

TEST(FormatTest, DaysAreLocal) {
    const UtcMicros now(20'000 * kDayUs + 3'600'000'000);   // 01:00 UTC
    EXPECT_EQ(day(UtcMicros(20'000 * kDayUs + 1), now, 0), "Today");
    EXPECT_EQ(day(UtcMicros(20'000 * kDayUs - 1), now, 0), "Yesterday");
    // Two hours west of UTC both instants are on the same local day.
    EXPECT_EQ(day(UtcMicros(20'000 * kDayUs - 1), now, -120), "Today");
    EXPECT_EQ(day(UtcMicros(0), now, 0), "1 Jan 1970");
}

TEST(LibraryTextTest, InitialsAndSettings) {
    EXPECT_EQ(initials("Red Dead Redemption 2"), "RD");
    EXPECT_EQ(initials("portal"), "P");
    EXPECT_EQ(initials("  "), "");
    EXPECT_EQ(initials("\xC3\x89toile-run"), "\xC3\x89R");
    EXPECT_EQ(settingsText(stated(3840, 2160, "high")), std::string("4K") + kDot + "High");
    EXPECT_EQ(settingsText(stated(3440, 1440, "")), "3440\xC3\x97""1440");
    EXPECT_EQ(settingsText(nlohmann::json::object()), "");
}

TEST_F(LibraryTest, AnEmptyLibraryDiffersFromNoMatches) {
    auto empty = loadLibrary(*store, {}, kNow);
    ASSERT_TRUE(empty.ok());
    EXPECT_EQ(empty.value().total, 0);

    addGame("Alpha", std::nullopt);
    LibraryRequest request;
    request.search = "zzz";
    auto none = loadLibrary(*store, request, kNow);
    ASSERT_TRUE(none.ok());
    EXPECT_TRUE(none.value().games.empty());
    EXPECT_EQ(none.value().total, 1);
}

TEST_F(LibraryTest, CardsShowOnlyWhatIsStored) {
    const auto added = addGame("Alpha", std::string("C:\\Games\\Alpha\\alpha.exe"));
    const auto captured = addGame("Beta", std::nullopt);
    addSession(captured, kNow.utc.value - kDayUs, 1'080'000'000'000, stated(3840, 2160, "ultra"));

    LibraryRequest request;
    request.sort = GameSort::Name;
    auto view = loadLibrary(*store, request, kNow);
    ASSERT_TRUE(view.ok()) << view.error().userMessage;
    ASSERT_EQ(view.value().games.size(), 2u);

    const auto& a = view.value().games[0];
    EXPECT_EQ(a.id, added);
    EXPECT_EQ(a.status, CardStatus::Added);
    EXPECT_EQ(a.executable, "alpha.exe");
    EXPECT_FALSE(a.latest.has_value());
    EXPECT_FALSE(a.avgFps.has_value());

    const auto& b = view.value().games[1];
    EXPECT_EQ(b.status, CardStatus::ReportReady);
    ASSERT_TRUE(b.latest.has_value());
    EXPECT_EQ(b.latest->when, "Yesterday");
    EXPECT_EQ(b.latest->length, "18 min");
    EXPECT_EQ(b.latest->settings, std::string("4K") + kDot + "Ultra");
    EXPECT_FALSE(b.avgFps.has_value()) << "not analysed: no number may be shown";
}

TEST_F(LibraryTest, AMissingFileIsReportedEvenWithReports) {
    const auto id = addGame("Gone", std::string("C:\\Games\\gone.exe"), Availability::Missing);
    addSession(id, kNow.utc.value, 60'000'000'000, nlohmann::json::object());
    auto card = loadCard(*store, id, kNow);
    ASSERT_TRUE(card.ok()) << card.error().userMessage;
    EXPECT_EQ(card.value().status, CardStatus::Missing);
    EXPECT_FALSE(loadCard(*store, newId<GameTag>(), kNow).ok());
}

}  // namespace
