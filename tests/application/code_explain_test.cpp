// The plain-word explanations: exact text for the facts of the two Unity fixtures, and rules every sentence follows.
#include "application/code_explain.h"
#include "inspection/gamecode/code_findings.h"
#include "inspection/rules.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <list>
#include <sstream>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using inspection::gamecode::CodeRules;
using inspection::gamecode::kPerFrame;
using inspection::gamecode::kPerFrameNamed;
using Words = std::vector<std::string>;

struct Rows {
    std::list<InspectionEvidence> store;   // addresses stay put
    AreaFacts facts;
    explicit Rows(const char* area) { facts.area = area; }

    Rows& add(const std::string& ruleId, const std::string& source, EvidenceStrength strength, const std::string& observed,
              const std::string& reach = {}, const std::string& module = {}) {
        InspectionEvidence e;
        e.ruleId = ruleId;
        e.source = source;
        e.strength = strength;
        e.observed = observed;
        if (!reach.empty()) e.peField = reach;
        if (!module.empty()) e.moduleName = module;
        store.push_back(std::move(e));
        facts.evidence.push_back(&store.back());
        return *this;
    }
    Rows& code(const std::string& family, const std::string& reach, const std::string& chain) {
        return add("code." + family, "game_code",
                   reach == kPerFrameNamed ? EvidenceStrength::Weak : EvidenceStrength::Strong, chain, reach);
    }
    Words explain() const {
        std::map<std::string, std::string> labels;
        for (const auto& rule : inspection::embeddedRuleSet().rules) labels[rule.ruleId] = rule.label;
        return explainArea(facts, CodeRules::embedded(), labels);
    }
};

TEST(CodeExplain, TheMonoFixturesMemoryFacts) {
    Rows rows("memory");
    rows.code("forced_cleanup", kPerFrame, "EnemySpawner.Update > CacheTrimmer.TrimNow > GC.Collect")
        .code("forced_cleanup", kPerFrame, "EnemySpawner.Update > CacheTrimmer.TrimNow > Resources.UnloadUnusedAssets")
        .code("object_creation", kPerFrame, "EnemySpawner.Update > ProjectilePool.Rent > new GameObject");
    EXPECT_EQ(rows.explain(),
              (Words{"Code that runs every frame (EnemySpawner.Update) can start a memory cleanup that can make the game wait.",
                     "The same code can also create new game objects.",
                     "These files show that this can happen, not how often."}));
}

TEST(CodeExplain, TheIl2cppFixturesRowsElsewhereDoNotRepeatWhatRunsEveryFrame) {
    Rows rows("memory");
    rows.code("forced_cleanup", kPerFrame, "EnemySpawner.Update > GC.Collect")
        .code("forced_cleanup", "call", "CacheTrimmer.TrimNow > GC.Collect")
        .code("object_creation", kPerFrame, "EnemySpawner.Update > new GameObject")
        .code("object_creation", "call", "ProjectilePool.Rent > new GameObject");
    EXPECT_EQ(rows.explain(),
              (Words{"Code that runs every frame (EnemySpawner.Update) can start a memory cleanup that can make the game wait.",
                     "The same code can also create new game objects.",
                     "These files show that this can happen, not how often."}));
}

TEST(CodeExplain, TheFixturesOtherAreas) {
    Rows streaming("streaming");
    streaming.code("blocking_load", "call", "ChunkStreamer.ReadBlocking > File.ReadAllBytes")
        .code("background_load", "call", "ChunkStreamer.LoadChunk (coroutine or async) > AssetBundle.LoadFromFileAsync");
    EXPECT_EQ(streaming.explain(),
              (Words{"The game\xE2\x80\x99s code can load files while the game waits and load files in the background "
                     "(ChunkStreamer.ReadBlocking and ChunkStreamer.LoadChunk).",
                     "These files show that this can happen, not how often."}));

    Rows threads("threads");
    threads.code("own_thread", "call", "PathfindingWorker.StartWorker > Thread.Start");
    EXPECT_EQ(threads.explain().front(),
              "The game\xE2\x80\x99s code can start a thread of its own (PathfindingWorker.StartWorker).");

    Rows loop("game_loop");
    loop.code("frame_pacing", "call", "EnemySpawner.Start > Application.set_targetFrameRate");
    EXPECT_EQ(loop.explain().front(),
              "The game\xE2\x80\x99s code can change the frame rate limit or screen sync (EnemySpawner.Start).");
}

TEST(CodeExplain, NamesAreCountedAndLongListsSaySo) {
    const auto first = [](int functions) {
        Rows rows("threads");
        for (int i = 0; i < functions; ++i) rows.code("own_thread", "call", "C" + std::to_string(i) + ".Go > Thread.Start");
        return rows.explain().front();
    };
    EXPECT_NE(first(1).find("(C0.Go)"), std::string::npos) << first(1);
    EXPECT_NE(first(2).find("(C0.Go and C1.Go)"), std::string::npos) << first(2);
    EXPECT_NE(first(3).find("(C0.Go, C1.Go and 1 more)"), std::string::npos) << first(3);
    EXPECT_NE(first(5).find("(C0.Go, C1.Go and 3 more)"), std::string::npos) << first(5);
    // A family whose rows were cut off cannot say how many there are.
    const int full = static_cast<int>(inspection::gamecode::kRowsPerFamily);
    EXPECT_NE(first(full).find("(C0.Go, C1.Go and others)"), std::string::npos) << first(full);
}

TEST(CodeExplain, WeakEvidenceOnlySaysMay) {
    Rows code("memory");
    code.code("object_creation", kPerFrameNamed, "Spawner.Update > new GameObject");
    const Words said = code.explain();
    EXPECT_NE(said.front().find("may create new game objects"), std::string::npos) << said.front();
    EXPECT_EQ(said.front().find(" can "), std::string::npos) << said.front();

    Rows imports("threads");
    imports.add("thread.create", "pe_import", EvidenceStrength::Weak, "kernel32.dll!CreateThread", {}, "KERNEL32.dll");
    EXPECT_EQ(imports.explain().front(),
              "The program may start and manage threads, parts of the program that run side by side (Thread creation API).");
}

TEST(CodeExplain, FilesImportsAndGhidraResultsReadAsSentences) {
    Rows rendering("rendering");
    rendering.add("gfx.d3d12", "pe_import", EvidenceStrength::Strong, "d3d12.dll!D3D12CreateDevice", {}, "d3d12.dll")
        .add("gfx.dxgi", "pe_import", EvidenceStrength::Strong, "dxgi.dll!CreateDXGIFactory2", {}, "dxgi.dll");
    EXPECT_EQ(rendering.explain(), (Words{"The program can draw with the graphics card (Direct3D 12 and DXGI).",
                                          "Which of these is used during play needs a recording."}));

    Rows engine("engine");
    engine.add("engine.unity.player", "file_scan", EvidenceStrength::Strong, "UnityPlayer.dll")
        .add("engine.unity.data", "file_scan", EvidenceStrength::Weak, "Game_Data");
    EXPECT_EQ(engine.explain(), Words{"The game\xE2\x80\x99s files show that it uses Unity."});

    Rows features("features");
    features.add("up.dlss", "file_scan", EvidenceStrength::Strong, "nvngx_dlss.dll");
    EXPECT_EQ(features.explain(), (Words{"The game\xE2\x80\x99s files include NVIDIA DLSS super resolution.",
                                         "Whether a feature is switched on depends on the game\xE2\x80\x99s settings."}));

    Rows ghidra("memory");
    ghidra.add("deep.api_refs.allocator", "ghidra", EvidenceStrength::Strong, "4 function(s)", {}, "VirtualAlloc")
        .add("deep.api_refs.allocator", "ghidra", EvidenceStrength::Strong, "1 function(s)", {}, "HeapAlloc");
    EXPECT_EQ(ghidra.explain().front(),
              "The program\xE2\x80\x99s code calls Windows functions that can ask Windows for memory (VirtualAlloc and "
              "HeapAlloc).");

    EXPECT_EQ(Rows("sync").explain(), (Words{"Nothing Ludoris read points to threads waiting for each other.",
                                             "This is not proof that it is absent."}));
}

TEST(CodeExplain, ScrambledNamesAreDescribedByCountsAlone) {
    Rows rows("memory");
    rows.facts.scrambled = {{"forced_cleanup", 2, 1}, {"object_creation", 4, 0}};
    EXPECT_EQ(rows.explain(),
              (Words{"Code that runs every frame can start a memory cleanup that can make the game wait.",
                     "Elsewhere, the code can create new game objects.",
                     "Names in this build are scrambled, so no function is named.",
                     "These files show that this can happen, not how often."}));
}

TEST(CodeExplain, LongAndHostileNamesAreMadeReadable) {
    Rows rows("threads");
    rows.code("own_thread", "call", std::string(400, 'x') + "\n\xE2\x80\xAE<b>.Go > Thread.Start");
    const std::string said = rows.explain().front();
    EXPECT_LT(said.size(), 160u) << said;
    EXPECT_EQ(said.find('\n'), std::string::npos);
    EXPECT_EQ(said.find("\xE2\x80\xAE"), std::string::npos) << "no direction override";

    Rows wide("threads");
    std::string name;
    for (int i = 0; i < 40; ++i) name += "\xE6\x95\xB5";   // a three-byte character, cut between characters only
    wide.code("own_thread", "call", name + " > Thread.Start");
    const std::string cut = wide.explain().front();
    EXPECT_NE(cut.find("\xE6\x95\xB5\xE2\x80\xA6)"), std::string::npos) << cut;
}

// Every sentence the function can make, from every rule in every strength and place: none claims what files cannot show.
TEST(CodeExplain, NoSentenceUsesAWordThatClaimsBehaviourOrCost) {
    Words all;
    const auto collect = [&all](const Rows& rows) {
        const Words said = rows.explain();
        EXPECT_GE(said.size(), 1u);
        EXPECT_LE(said.size(), 4u);
        all.insert(all.end(), said.begin(), said.end());
    };
    const char* const areas[] = {"rendering", "memory", "streaming", "threads", "sync", "game_loop", "engine", "features",
                                 "protection"};
    for (const char* area : areas) collect(Rows(area));
    for (const auto& rule : CodeRules::embedded().rules()) {
        EXPECT_FALSE(rule.can.empty()) << rule.family;
        for (const char* reach : {kPerFrame, kPerFrameNamed, "call"}) {
            Rows rows("memory");
            rows.code(rule.family, reach, "A.Update > B.C");
            collect(rows);
        }
    }
    for (const auto& rule : inspection::embeddedRuleSet().rules)
        for (const char* area : areas)
            for (const auto strength : {EvidenceStrength::Strong, EvidenceStrength::Weak}) {
                Rows rows(area);
                rows.add(rule.ruleId, "pe_import", strength, "a.dll!F", {}, "a.dll");
                const Words said = rows.explain();
                // The rule's own label is a name, not a claim.
                for (std::string sentence : said) {
                    if (const auto at = sentence.find(rule.label); at != std::string::npos) sentence.erase(at, rule.label.size());
                    all.push_back(sentence);
                }
            }
    const Words banned{"does", "causes", "cause", "slow", "slows", "slower", "stutter", "stutters", "should", "recommend"};
    for (const std::string& sentence : all) {
        std::string lower;
        for (const char c : sentence) lower += std::isalpha(static_cast<unsigned char>(c)) ? static_cast<char>(std::tolower(c)) : ' ';
        std::istringstream words(lower);
        for (std::string word; words >> word;)
            EXPECT_EQ(std::find(banned.begin(), banned.end(), word), banned.end()) << word << " in: " << sentence;
    }
}

}  // namespace
