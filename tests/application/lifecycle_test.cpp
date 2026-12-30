// Temporary recordings and capture limits over a temp store. No session here was measured.
#include "application/capture_setup.h"
#include "application/temporary.h"
#include "platform/uuid_gen.h"
#include "storage/preferences.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

struct OneGame {
    ::ludoris::testing::TempDir dir{"lifecycle"};
    std::unique_ptr<Store> store;
    GameId game = newId<GameTag>();

    OneGame() {
        auto opened = Store::open(dir.path() / "data");
        EXPECT_TRUE(opened.ok()) << opened.error().technicalDetail;
        store = std::move(opened).value();
        GameRow row;
        row.profile.id = game;
        row.profile.displayName = "Synthetic Game";
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(1);
        row.pathIdentity = std::string(64, 'a');
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), row).ok());
    }

    SessionId session(CaptureState state) {
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = state;
        s.startUtc = UtcMicros(2);
        s.createdUtc = s.updatedUtc = UtcMicros(2);
        auto g = store->lock();
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        return s.id;
    }
    bool exists(const SessionId& id) {
        auto g = store->lock();
        return sessions::get(g.db(), id).ok();
    }
};

TEST(TemporaryRecordings, OnlyMarkedFinishedSessionsAreRemoved) {
    OneGame world;
    const SessionId kept = world.session(CaptureState::Completed);
    const SessionId temporary = world.session(CaptureState::Completed);
    const SessionId failed = world.session(CaptureState::Failed);
    ASSERT_TRUE(markTemporary(*world.store, temporary).ok());
    ASSERT_TRUE(markTemporary(*world.store, failed).ok());

    const auto removed = removeTemporary(*world.store);
    ASSERT_TRUE(removed.ok()) << removed.error().technicalDetail;
    EXPECT_EQ(removed.value(), 2);
    EXPECT_TRUE(world.exists(kept));
    EXPECT_FALSE(world.exists(temporary));
    EXPECT_FALSE(world.exists(failed));
    EXPECT_EQ(removeTemporary(*world.store).value(), 0);
}

TEST(TemporaryRecordings, ARunningSessionIsLeftAlone) {
    OneGame world;
    const SessionId running = world.session(CaptureState::Recording);
    ASSERT_TRUE(markTemporary(*world.store, running).ok());
    EXPECT_EQ(removeTemporary(*world.store).value(), 0);
    EXPECT_TRUE(world.exists(running));
}

TEST(TemporaryRecordings, MarkingAnUnknownSessionFails) {
    OneGame world;
    EXPECT_FALSE(markTemporary(*world.store, newId<SessionTag>()).ok());
}

TEST(CaptureLimits, ComeFromThePreferences) {
    OneGame world;
    const CaptureLimits defaults = captureLimits(*world.store);
    EXPECT_EQ(defaults.sampleIntervalMs, 1000);
    EXPECT_EQ(defaults.recordLimitSeconds, 0) << "until the game closes";
    EXPECT_FALSE(defaults.retainRaw);

    PreferenceService preferences(*world.store);
    ASSERT_TRUE(preferences.set("capture.record_limit_s", 600).ok());
    ASSERT_TRUE(preferences.set("capture.retain_raw", true).ok());
    const CaptureLimits changed = captureLimits(*world.store);
    EXPECT_EQ(changed.recordLimitSeconds, 600);
    EXPECT_TRUE(changed.retainRaw);
}

TEST(CaptureUnavailable, OnlyAMissingCapabilityMakesRecordingUnavailable) {
    capture::PreflightReport report;
    report.items = {{"profile.file", "Game file", "blocked", "", "moved"}};
    EXPECT_FALSE(captureUnavailable(report));
    report.items.push_back({"etw.realtime_rights", "Rights", "blocked", "", "not granted"});
    EXPECT_TRUE(captureUnavailable(report));
}

}  // namespace
