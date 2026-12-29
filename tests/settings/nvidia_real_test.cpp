// Reads the real driver's settings for the test renderer. Nothing is created, changed or saved.
#include "inspection/settings/nvidia_profile.h"
#include "platform/text.h"

#include <gtest/gtest.h>

namespace ludoris::inspection::settings {
namespace {

TEST(NvidiaProfileRealTest, ReadsTheDriverSettingsForTheTestRenderer) {
#ifndef LUDORIS_TEST_RENDERER
    GTEST_SKIP() << "the test renderer is not built";
#else
    auto drs = makeSystemNvidiaDrs();
    const NvidiaProfile profile = readNvidiaProfile(*drs, pathFromUtf8(LUDORIS_TEST_RENDERER));
    if (profile.status == MetricStatus::Unsupported) GTEST_SKIP() << profile.reason;
    ASSERT_EQ(profile.status, MetricStatus::Ok) << profile.reason;
    // The renderer has no profile of its own, so anything reported comes from the global profile.
    EXPECT_FALSE(profile.applicationProfile);
    for (const auto& setting : profile.settings) {
        EXPECT_FALSE(setting.name.empty());
        EXPECT_FALSE(setting.text.empty());
        EXPECT_FALSE(setting.fromApplication);
    }
#endif
}

}  // namespace
}  // namespace ludoris::inspection::settings
