// Settings stored with a recording: split into records small enough for the spool, and read back unchanged.
#include "application/settings_capture.h"
#include "domain/conditions.h"

#include <gtest/gtest.h>

namespace ludoris::application {
namespace {

namespace st = inspection::settings;

st::SettingsSnapshot snapshotWithManyItems() {
    st::SettingsSnapshot s;
    s.takenUtcMicros = 5;
    st::GameSettingsFile file;
    file.reader = "unreal";
    file.fileName = "GameUserSettings.ini";
    for (int i = 0; i < 200; ++i)
        file.items.push_back({"sg.SettingWithALongName_" + std::to_string(i), std::string(60, 'v'), SettingMeaning::QualityGroup});
    s.games = {file};
    st::WindowsSettings windows;
    windows.gameMode = "on";
    s.windows = windows;
    return s;
}

TEST(SettingsFacts, EveryRecordFitsAndTheSnapshotComesBack) {
    const auto original = snapshotWithManyItems();
    const auto facts = settingsFacts(original);
    std::vector<storage::FactRow> rows;
    std::int64_t seq = 0;
    for (const auto& [kind, value] : facts) {
        EXPECT_LT(value.dump().size(), 4096u) << kind;
        rows.push_back({kind, seq++, value});
    }
    const auto back = snapshotFromFacts(rows);
    ASSERT_TRUE(back.has_value());
    ASSERT_EQ(back->games.size(), 1u);
    EXPECT_EQ(back->games[0].items, original.games[0].items);
    ASSERT_TRUE(back->windows.has_value());
    EXPECT_EQ(back->windows->gameMode, "on");
}

TEST(SettingsFacts, NoFactsMeansNoSnapshot) { EXPECT_FALSE(snapshotFromFacts({}).has_value()); }

TEST(Conditions, DetectedValuesNeverReplaceWhatIsThere) {
    TestConditions mine, detected;
    mine.vsync = {OnOffUnknown::Off, ValueSource::Manual};
    detected.vsync = {OnOffUnknown::On, ValueSource::Detected, "game settings file"};
    detected.width = {1920, ValueSource::Detected, "game settings file"};
    detected.capMode = CapMode::Capped;
    detected.fpsCap = {60, ValueSource::Detected, "game settings file"};
    fillUnknown(mine, detected);
    EXPECT_EQ(mine.vsync.value, OnOffUnknown::Off);
    EXPECT_EQ(mine.width.value, 1920);
    EXPECT_EQ(mine.capMode, CapMode::Capped);
    EXPECT_EQ(mine.fpsCap.value, 60);
}

}  // namespace
}  // namespace ludoris::application
