// On/off settings written by the desktop shell must reach the store and come back.
#include "application/settings.h"
#include "storage/preferences.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;

TEST(Settings, EveryOnOffSettingSurvivesReopeningTheStore) {
    ::ludoris::testing::TempDir dir{"settings"};
    int checked = 0;
    for (const auto& definition : storage::preferenceDefinitions()) {
        if (definition.type != storage::PrefType::Bool) continue;
        ++checked;
        const bool initial = definition.defaultValue.get<bool>();
        {
            auto store = storage::Store::open(dir.path() / "data");
            ASSERT_TRUE(store.ok());
            EXPECT_EQ(application::flag(*store.value(), definition.key), initial) << definition.key;
            ASSERT_TRUE(application::setFlag(*store.value(), definition.key, !initial).ok()) << definition.key;
        }
        auto store = storage::Store::open(dir.path() / "data");
        ASSERT_TRUE(store.ok());
        EXPECT_EQ(application::flag(*store.value(), definition.key), !initial) << definition.key;
    }
    EXPECT_GE(checked, 7);
}

TEST(Settings, AnUnknownOrNonBooleanKeyReadsAsOffAndCannotBeSet) {
    ::ludoris::testing::TempDir dir{"settings"};
    auto store = storage::Store::open(dir.path() / "data");
    ASSERT_TRUE(store.ok());
    EXPECT_FALSE(application::flag(*store.value(), "no.such.setting"));
    EXPECT_FALSE(application::flag(*store.value(), "layout.view"));
    EXPECT_FALSE(application::setFlag(*store.value(), "layout.view", true).ok());
}

}  // namespace
