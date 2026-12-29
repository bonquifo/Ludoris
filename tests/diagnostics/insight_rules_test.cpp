// D08, D11 at the screen's rate, D13, D14 and D15 (GAME_INSIGHT_PLAN). Every window is a SYNTHETIC fixture.
#include "analysis/rules/rules.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::analysis {
namespace {

constexpr std::int64_t kWin = 5'000'000'000;

struct Fixture {
    std::vector<WindowFeatures> windows;
    std::vector<HitchContext> hitches;
    SessionContext session;
    RulesConfig config;

    explicit Fixture(int count = 24) {
        session.hasFrames = true;
        session.attributionVerified = true;
        session.activeSeconds = 5.0 * count;
        for (int i = 0; i < count; ++i) {
            WindowFeatures w;
            w.index = i;
            w.startNs = i * kWin;
            w.endNs = (i + 1) * kWin;
            w.evaluable = true;
            w.frames = 300;
            w.medianMs = 10.0;
            windows.push_back(w);
        }
    }
    RuleOutcome run(const std::string& rule) const {
        for (auto& r : evaluateRules(RuleInputs{windows, hitches, session, config}))
            if (r.ruleId == rule) return r;
        ADD_FAILURE() << "no rule " << rule;
        return {};
    }
    void shown(double drawn, double onScreen, double clusterShare) {
        for (auto& w : windows) {
            w.drawnFps = drawn;
            w.shownFps = onScreen;
            w.shownClusterFps = onScreen;
            w.shownClusterShare = clusterShare;
        }
    }
};

TEST(InsightRules, D13FewerFramesShownAtOneRate) {
    Fixture f;
    f.shown(207, 60, 0.95);
    f.session.displayRefreshHz = 60;
    const auto r = f.run("D13");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.classification, "frames_not_shown");
    EXPECT_EQ(r.confidence, Confidence::Observed);
}

TEST(InsightRules, D13NotTriggeredWhenShownOrScattered) {
    Fixture all;
    all.shown(144, 143, 0.95);
    EXPECT_EQ(all.run("D13").state, RuleState::NotTriggered);
    Fixture scattered;
    scattered.shown(207, 90, 0.3);
    EXPECT_EQ(scattered.run("D13").state, RuleState::NotTriggered);
}

TEST(InsightRules, D13NotEvaluableWithFrameGenerationOrWithoutDisplayed) {
    Fixture generated;
    generated.shown(207, 60, 0.95);
    generated.session.generatedFramesPresent = true;
    EXPECT_EQ(generated.run("D13").state, RuleState::NotEvaluable);
    EXPECT_EQ(Fixture().run("D13").state, RuleState::NotEvaluable);
}

TEST(InsightRules, D14RiseWithoutRecovery) {
    Fixture f;
    for (std::size_t i = 0; i < f.windows.size(); ++i) f.windows[i].medianMs = i < 6 ? 10.0 : i < 12 ? 11.0 : 13.0;
    const auto r = f.run("D14");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.classification, "frame_rate_fell");
}

TEST(InsightRules, D14NotTriggeredAfterRecoveryAndNotEvaluableWhenShort) {
    Fixture recovered;
    for (std::size_t i = 0; i < recovered.windows.size(); ++i)
        recovered.windows[i].medianMs = i >= 6 && i < 12 ? 14.0 : i >= 18 ? 12.0 : 10.0;
    EXPECT_EQ(recovered.run("D14").state, RuleState::NotTriggered);
    EXPECT_EQ(Fixture(4).run("D14").state, RuleState::NotEvaluable);
}

TEST(InsightRules, D08NeedsGrowthAndRepeatedHitches) {
    Fixture none;
    EXPECT_EQ(none.run("D08").state, RuleState::NotEvaluable);
    Fixture quiet;
    quiet.session.shaderCacheBytesGrown = 8.0 * 1024 * 1024;
    EXPECT_EQ(quiet.run("D08").state, RuleState::NotTriggered);
    Fixture f = quiet;
    for (int i = 0; i < 6; ++i) {
        HitchContext h;
        h.startNs = i * kWin;
        h.endNs = h.startNs + 80'000'000;
        h.peakMs = 80;
        f.hitches.push_back(h);
    }
    const auto r = f.run("D08");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.confidence, Confidence::Possible);
}

TEST(InsightRules, D15NeedsModuleRecords) {
    Fixture f;
    EXPECT_EQ(f.run("D15").state, RuleState::NotEvaluable);
    f.session.modulesSeen = true;
    EXPECT_EQ(f.run("D15").state, RuleState::NotTriggered);
    f.session.overlayModules = {"overlay.dll"};
    EXPECT_EQ(f.run("D15").state, RuleState::Triggered);
}

}  // namespace
}  // namespace ludoris::analysis
