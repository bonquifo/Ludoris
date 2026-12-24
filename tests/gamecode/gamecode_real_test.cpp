// Acceptance: the facts of the self-made Unity project (tests\fixtures\unity), read from its Mono and IL2CPP builds with
// the shipped copy of REA. Label `gamecode_real`; skips, saying so, when REA or the builds are not there. Nothing here
// starts a fixture game.
#include "../../src/inspection/gamecode/game_code_analyzer.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <iostream>

namespace ludoris::inspection::gamecode {
namespace {

namespace fs = std::filesystem;
using ludoris::testing::TempDir;

const fs::path kRepo = fromUtf8(LUDORIS_REPO_ROOT);

class GameCodeRealTest : public ::testing::TestWithParam<const char*> {};

TEST_P(GameCodeRealTest, ReadsTheFactsOfTheFixtureProject) {
    const bool il2cpp = std::string(GetParam()) == "IL2CPP";
    const fs::path exe = kRepo / L"out" / L"fixtures" / L"unity" / GetParam() / L"LudorisUnityFixture.exe";
    if (!fs::exists(kRepo / L"external" / L"rea" / L"node.exe")) GTEST_SKIP() << "external\\rea is not there: run tools\\bootstrap-rea.ps1";
    if (!fs::exists(exe)) GTEST_SKIP() << "no fixtures: run tools\\build-unity-fixture.ps1";

    TempDir dir("gamecode");
    auto root = storage::DataRoot::open(dir / L"data").value();
    GameCodeOptions options;
    options.appDirectory = kRepo / L"out";
    GameCodeAnalyzer analyzer(root, options, nullptr);
    std::string reason;
    ASSERT_EQ(analyzer.capabilityStatus(exe, reason), MetricStatus::Ok) << reason;
    const auto out = analyzer.analyze(exe, "unused", {});
    ASSERT_TRUE(out) << out.error().userMessage << " " << out.error().technicalDetail;

    std::cout << out.value().details.dump(1) << "\n";
    for (const auto& n : out.value().notes) std::cout << "note: " << n << "\n";
    for (const auto& e : out.value().evidence)
        std::cout << e.ruleId << " [" << e.peField.value_or("") << "] " << e.observed << "\n";

    EXPECT_FALSE(out.value().analysisIncomplete);
    const auto reach = [&](const std::string& observed) -> std::string {
        for (const auto& e : out.value().evidence)
            if (e.observed == observed) return e.peField.value_or("");
        return "absent";
    };
    const std::string update = "EnemySpawner.Update > ";
    // The compiler inlines TrimNow and Rent into Update in the IL2CPP build.
    EXPECT_EQ(reach(update + (il2cpp ? "" : "CacheTrimmer.TrimNow > ") + "GC.Collect"), "per_frame");
    EXPECT_EQ(reach(update + (il2cpp ? "" : "CacheTrimmer.TrimNow > ") + "Resources.UnloadUnusedAssets"), "per_frame");
    EXPECT_EQ(reach(update + (il2cpp ? "" : "ProjectilePool.Rent > ") + "new GameObject"), "per_frame");
    EXPECT_EQ(reach("ChunkStreamer.ReadBlocking > File.ReadAllBytes"), "call");
    EXPECT_EQ(reach("ChunkStreamer.LoadChunk (coroutine or async) > AssetBundle.LoadFromFileAsync"), "call");
    EXPECT_EQ(reach("PathfindingWorker.StartWorker > Thread.Start"), "call");
    EXPECT_EQ(reach("PathfindingWorker.Loop > Monitor.Enter"), "call");
    EXPECT_EQ(reach("PathfindingWorker.Loop > Thread.Sleep"), "call");
    if (!il2cpp) EXPECT_EQ(reach("EnemySpawner.Start > Application.set_targetFrameRate"), "call");
    // Nothing per-frame goes through the coroutine or the functions Update never calls.
    for (const auto& e : out.value().evidence)
        if (e.peField != "call") EXPECT_EQ(e.observed.rfind("EnemySpawner.Update", 0), 0u) << e.observed;
}

INSTANTIATE_TEST_SUITE_P(Builds, GameCodeRealTest, ::testing::Values("Mono2x", "IL2CPP"),
                         [](const auto& info) { return std::string(info.param); });

}  // namespace
}  // namespace ludoris::inspection::gamecode
