// The estimators of "how this game works" over SYNTHETIC inputs: positive, negative, contradiction and missing data.
#include "analysis/traits/traits.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::analysis::traits {
namespace {

Trait of(const Inputs& in, const std::string& id) {
    for (auto& t : evaluate(in))
        if (t.id == id) return t;
    ADD_FAILURE() << "no trait " << id;
    return {};
}

Recording recording(double seconds = 600) {
    Recording r;
    r.sessionId = "session";
    r.seconds = seconds;
    return r;
}

TEST(Traits, EmptyInputsAreUnknownWithAReason) {
    for (const auto& t : evaluate(Inputs{})) {
        EXPECT_EQ(t.level, Level::Unknown) << t.id;
        EXPECT_TRUE(t.why.has_value()) << t.id;
        EXPECT_TRUE(t.value.empty()) << t.id;
    }
}

TEST(Traits, OneSourceIsPossibleTwoAreLikelyAndDisagreementIsPossible) {
    Inputs in;
    auto r = recording();
    r.observed.presentation = PresentationSummary{PresentModeKind::ComposedFlip, 0.99, 1, false, {}};
    in.recordings = {r};
    EXPECT_EQ(of(in, "window_mode").level, Level::Possible);
    in.settingsNow = {{"window_mode", "FullscreenMode", "1", "game settings"}};
    EXPECT_EQ(of(in, "window_mode").level, Level::Likely);
    in.settingsNow = {{"window_mode", "FullscreenMode", "0", "game settings"}};
    const auto clash = of(in, "window_mode");
    EXPECT_EQ(clash.level, Level::Possible);
    EXPECT_FALSE(clash.against.empty());
}

TEST(Traits, ExperimentRaisesAndLowers) {
    Inputs in;
    auto r = recording();
    r.observed.presentation = PresentationSummary{PresentModeKind::ComposedFlip, 0.99, 1, false, {}};
    in.recordings = {r};
    EXPECT_EQ(of(in, "vsync").experiment, "display_cap");
    in.experiments = {{"display_cap", true, true}};
    EXPECT_EQ(of(in, "vsync").level, Level::Likely);
    in.experiments = {{"display_cap", true, false}};
    EXPECT_EQ(of(in, "vsync").level, Level::Possible);
}

TEST(Traits, AKnownEnginesThreadNamesGiveRolesAndTheBusiestOneInSlowSeconds) {
    Inputs in;
    in.inspected = true;
    in.engine = "unreal";
    auto r = recording();
    r.observed.threads = {{1, 10, "", 0, {}, 100.0, {}},   {2, 11, "RenderThread 0", 0, {}, 80.0, {}},
                          {3, 12, "RHIThread", 0, {}, 40.0, {}}, {4, 13, "Foreground Worker #0", 0, {}, 30.0, {}},
                          {5, 14, "Some Other Thread", 0, {}, 1.0, {}}};
    r.busiestInSlowSeconds = {1, 1, 1, 2};
    in.recordings = {r};
    const auto roles = of(in, "thread_roles");
    EXPECT_EQ(roles.value, "engine");
    EXPECT_EQ(roles.numbers.at("game"), 1) << "the unnamed first thread is the game thread";
    EXPECT_EQ(roles.numbers.at("render"), 1);
    EXPECT_EQ(roles.numbers.at("rhi"), 1);
    EXPECT_EQ(roles.numbers.at("workers"), 1);
    const auto busy = of(in, "engine_busiest");
    EXPECT_EQ(busy.value, "game");
    EXPECT_NEAR(busy.numbers.at("share"), 0.75, 1e-9);
    EXPECT_EQ(busy.level, Level::Possible);
    in.recordings[0].findings = {{"D02", "cpu_side", {}}};
    EXPECT_EQ(of(in, "engine_busiest").level, Level::Likely);

    in.engine = "unity";
    in.recordings[0].observed.threads[1].name = "UnityGfxDeviceWorker";
    in.recordings[0].busiestInSlowSeconds = {2, 2};
    EXPECT_EQ(of(in, "engine_busiest").value, "render");
    in.engine.clear();
    EXPECT_EQ(of(in, "engine_busiest").level, Level::Unknown);
}

TEST(Traits, FramesShownIsObserved) {
    Inputs in;
    auto r = recording();
    r.drawnFps = 207;
    r.shownFps = 60;
    in.recordings = {r};
    const auto t = of(in, "frames_shown");
    EXPECT_EQ(t.level, Level::Observed);
    EXPECT_EQ(t.value, "fewer_shown");
}

TEST(Traits, MemoryGrowthPatterns) {
    Inputs in;
    auto r = recording();
    r.privateStart = 2e9;
    r.privateEarly = 3.8e9;
    r.privateEnd = 4e9;
    r.privatePeak = 4e9;
    in.recordings = {r};
    EXPECT_EQ(of(in, "memory_growth").value, "while_loading");
    in.recordings[0].privateEarly = 2.2e9;
    EXPECT_EQ(of(in, "memory_growth").value, "steady");
    in.recordings[0].privateEnd = in.recordings[0].privatePeak = 2.05e9;
    EXPECT_EQ(of(in, "memory_growth").value, "level");
    in.recordings[0].seconds = 20;
    EXPECT_EQ(of(in, "memory_growth").level, Level::Unknown);
}

TEST(Traits, SkippedThreadsSayWhy) {
    Inputs in;
    auto r = recording();
    r.observed.threadSamplingNote = "anti-cheat software";
    in.recordings = {r};
    const auto t = of(in, "busy_thread");
    EXPECT_EQ(t.level, Level::Unknown);
    EXPECT_EQ(t.why, Why::ThreadsSkipped);
}

TEST(Traits, ProtectionFromFiles) {
    Inputs in;
    in.inspected = true;
    EXPECT_EQ(of(in, "protection").value, "none_found");
    in.encryptedCode = true;
    EXPECT_EQ(of(in, "protection").value, "encrypted_code");
}

TEST(Traits, BusiestFunctionsAreNamedOnlyWhereKnown) {
    Inputs in;
    auto r = recording();
    CpuSampleSummary samples;
    samples.total = 1000;
    samples.functions = {{0x1000, 0.20}, {0x2000, 0.10}};
    r.observed.cpuSamples = samples;
    in.recordings = {r};
    EXPECT_EQ(of(in, "hot_code").value, "unnamed");
    in.recordings.front().functionNames = {{0x1000, "Enemy.Update"}};
    const auto t = of(in, "hot_code");
    EXPECT_EQ(t.value, "named");
    ASSERT_EQ(t.names.size(), 2u);
    EXPECT_EQ(t.names[0], "Enemy.Update");
    EXPECT_EQ(t.names[1], "function at 0x2000");
}

TEST(Traits, ThePresentingRuntimeSupportsOrContradictsTheFiles) {
    Inputs in;
    in.inspected = true;
    in.files = {{"gfx.d3d11", "graphics_api", "pe_import", "d3d11.dll", "Direct3D 11"}};
    auto r = recording();
    r.observed.facts = {{"present_runtime", 0, {{"runtime", "DXGI"}}}};
    in.recordings = {r};
    EXPECT_EQ(of(in, "graphics_api").level, Level::Likely);
    in.recordings.front().observed.facts = {{"present_runtime", 0, {{"runtime", "D3D9"}}}};
    EXPECT_FALSE(of(in, "graphics_api").against.empty());
}

TEST(Traits, OneGraphicsLibraryFoundTwiceIsNamedOnce) {
    Inputs in;
    in.inspected = true;
    in.files = {{"gfx.d3d11", "graphics_api", "pe_import", "d3d11.dll", "Direct3D 11"},
                {"sig.gfx.d3d11", "graphics_api", "string", "game.exe", "Direct3D 11 device creation"}};
    EXPECT_EQ(of(in, "graphics_api").names, std::vector<std::string>{"Direct3D 11"});
}

TEST(Traits, NoCapInTheDriverIsEvidenceButExplainsNoPace) {
    Inputs in;
    in.recordings = {recording()};
    in.settingsNow = {{"frame_cap", "max_frame_rate", "0", "NVIDIA profile"}};
    const auto none = of(in, "frame_cap");
    EXPECT_EQ(none.value, "none");
    EXPECT_FALSE(none.sources.empty());

    // Frames held at a rate that neither the game nor the driver asks for counts against the game's "no cap".
    in.settingsNow.push_back({"frame_cap", "max_fps", "0", "game settings"});
    in.recordings.front().drawnFps = 143;
    in.recordings.front().findings = {{"D11", "frame_cap", {{"matching_frame_rate", 143.0}}}};
    EXPECT_FALSE(of(in, "frame_cap").against.empty());
}

}  // namespace
}  // namespace ludoris::analysis::traits
