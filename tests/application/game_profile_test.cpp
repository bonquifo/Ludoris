// The game profile view over a real inspection of this test program's own executable (read-only).
#include "application/game_profile.h"
#include "inspection/inspection_service.h"
#include "storage/profile_service.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

using namespace ludoris;
using namespace ludoris::application;

const Now kNow{UtcMicros(1'800'000'000'000'000), 0};

struct GameProfileTest : ::testing::Test {
    ludoris::testing::TempDir temp{"app-profile"};
    ludoris::testing::TempDir folder{"app-game"};
    std::unique_ptr<storage::Store> store = storage::Store::open(temp.path()).value();

    GameId addCopyOfOwnExecutable() {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        const auto copy = folder.path() / L"profiled.exe";
        std::filesystem::copy_file(self, copy);
        storage::ProfileService profiles(*store);
        storage::AddGameRequest request;
        request.path = copy;
        request.title = "Profiled";
        request.consentToSavePath = true;
        auto added = profiles.add(request);
        EXPECT_TRUE(added.ok() && added.value().profile);
        return added.value().profile->id;
    }
};

TEST_F(GameProfileTest, BeforeInspectionNothingIsClaimed) {
    const auto id = addCopyOfOwnExecutable();
    auto view = loadGameProfile(*store, id, kNow);
    ASSERT_TRUE(view.ok()) << view.error().userMessage;
    EXPECT_FALSE(view.value().inspected);
    EXPECT_TRUE(view.value().rows.empty());
    EXPECT_TRUE(view.value().subsystems.empty());
    EXPECT_TRUE(view.value().graphicsTitle.empty());
}

TEST_F(GameProfileTest, InspectionBecomesRowsThatSeparateFactsFromUnknowns) {
    const auto id = addCopyOfOwnExecutable();
    inspection::InspectionService inspector(*store);
    ASSERT_TRUE(inspector.inspect(id, {}).ok());
    auto result = loadGameProfile(*store, id, kNow);
    ASSERT_TRUE(result.ok()) << result.error().userMessage;
    const auto& view = result.value();
    EXPECT_TRUE(view.inspected);
    EXPECT_FALSE(view.failed);

    const auto row = [&view](const std::string& title) {
        const auto it = std::find_if(view.rows.begin(), view.rows.end(), [&](const ProfileRow& r) { return r.title == title; });
        EXPECT_NE(it, view.rows.end()) << title;
        return *it;
    };
    EXPECT_EQ(row("Windows executable").certainty, Certainty::Detected);
    EXPECT_NE(row("Windows executable").detail.find("x86-64"), std::string::npos);
    // Files alone never settle these two.
    EXPECT_EQ(row("CPU scheduling").certainty, Certainty::Unknown);
    EXPECT_EQ(row("Memory management").certainty, Certainty::Unknown);

    ASSERT_EQ(view.subsystems.size(), 8u);
    for (const auto& s : view.subsystems) {
        EXPECT_FALSE(s.summary.empty()) << s.key;
        EXPECT_FALSE(s.cannotShow.empty()) << s.key;
        // An area is Unknown exactly when the files hold no reference for it.
        EXPECT_EQ(s.certainty == Certainty::Unknown, s.references.empty()) << s.key;
    }
    const auto threads = std::find_if(view.subsystems.begin(), view.subsystems.end(),
                                      [](const CodeArea& s) { return s.key == "threads"; });
    ASSERT_NE(threads, view.subsystems.end());
    EXPECT_NE(threads->certainty, Certainty::Detected) << "imports of thread APIs are only weak evidence";
}

TEST_F(GameProfileTest, AnUnknownGameIsAnError) {
    EXPECT_FALSE(loadGameProfile(*store, newId<GameTag>(), kNow).ok());
}

}  // namespace
