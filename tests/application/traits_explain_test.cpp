// The words used for the estimates: confidence, "seems to", and never a claim about what makes a game run badly.
#include "application/traits_explain.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>

namespace ludoris::application {
namespace {

namespace traits = analysis::traits;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::vector<traits::Inputs> variety() {
    traits::Inputs empty;
    traits::Inputs rich;
    rich.inspected = true;
    traits::Recording r;
    r.sessionId = "s";
    r.seconds = 600;
    r.drawnFps = 207;
    r.shownFps = 60;
    r.untilDisplayedMs = 12;
    r.animationErrorMs = 0.4;
    r.gpu3dPercent = 90;
    r.busiestThreadCores = 0.95;
    r.privateStart = 1e9;
    r.privateEarly = 3e9;
    r.privateEnd = 3.1e9;
    r.privatePeak = 3.2e9;
    r.virtualPeak = 2e10;
    r.vramPeak = 9e9;
    r.vramCapacity = 1.6e10;
    r.readBytesEarly = 2e9;
    r.readBytesLater = 1e9;
    r.observed.shaderCacheBytesGrown = 5e7;
    r.observed.presentation = analysis::PresentationSummary{PresentModeKind::ComposedFlip, 1.0, 1, false, {}};
    r.observed.displays.push_back({0, 2560, 1440, 60, false, 144.0});
    rich.recordings = {r};
    return {empty, rich};
}

TEST(TraitWords, EveryItemHasATitleTextAndNoBannedWord) {
    for (const auto& in : variety()) {
        for (const auto& t : traits::evaluate(in)) {
            const auto item = explainTrait(t);
            EXPECT_NE(item.title, t.id) << t.id;
            EXPECT_FALSE(item.text.empty()) << t.id;
            EXPECT_FALSE(item.confidence.empty()) << t.id;
            const std::string text = lower(item.text);
            for (const char* banned : {"causes", "slow", "stutter"})
                EXPECT_EQ(text.find(banned), std::string::npos) << t.id << ": " << item.text;
        }
    }
}

TEST(TraitWords, EstimatesSaySeemsAndFactsDoNot) {
    for (const auto& t : traits::evaluate(variety()[1])) {
        if (t.id == "window_mode") EXPECT_NE(explainTrait(t).text.find("seems"), std::string::npos);
        if (t.id == "frames_shown") EXPECT_EQ(explainTrait(t).text.find("seems"), std::string::npos);
    }
}

TEST(TraitWords, CountsAndLibrariesReadNaturally) {
    traits::Inputs in;
    in.inspected = true;
    in.files = {{"gfx.d3d11", "graphics_api", "pe_import", "d3d11.dll", "Direct3D 11"}};
    for (const auto& t : traits::evaluate(in))
        if (t.id == "graphics_api")
            EXPECT_EQ(explainTrait(t).text, "The files reference Direct3D 11; that it is used during play is not shown yet.");
}

}  // namespace
}  // namespace ludoris::application
