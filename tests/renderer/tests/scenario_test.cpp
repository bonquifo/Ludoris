#include "options.h"

#include "renderer_limits.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::renderer;

namespace {
std::string doc(const std::string& phases) { return std::string("{\"schema\":\"ludoris.renderer_scenario/1.0\",\"phases\":") + phases + "}"; }
Result<RendererOptions> parseScenario(const std::string& json, std::vector<std::string> extra = {}) {
    std::vector<std::string> args = {"--scenario", json};
    args.insert(args.end(), extra.begin(), extra.end());
    return parseCommandLine(args);
}
}  // namespace

TEST(RendererScenario, PhasesOverrideTheCommandLineAndKeepTheRest) {
    auto r = parseScenario(
        doc(R"([{"name":"warm","duration_s":2,"cap_fps":60},
                {"name":"load","duration_s":3,"gpu_load":500,"cpu_work_ms":1.5,"alloc":"churn:50",
                 "hitches":[{"t_s":1,"ms":40}],"io_bursts":[{"t_s":0.5,"mb":16}]}])"),
        {"--cpu-work-ms", "4", "--io-dir", "C:\\x"});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " " << r.error().technicalDetail;
    const auto& plan = r.value().plan;
    ASSERT_EQ(plan.phases.size(), 2u);
    EXPECT_EQ(plan.durationS, 5);
    EXPECT_EQ(plan.phases[0].name, "warm");
    EXPECT_EQ(plan.phases[0].params.capFps, 60);
    EXPECT_EQ(plan.phases[0].params.cpuWorkMs, 4);  // inherited from --cpu-work-ms
    EXPECT_EQ(plan.phases[1].startS, 2);
    EXPECT_EQ(plan.phases[1].endS, 5);
    EXPECT_EQ(plan.phases[1].params.gpuLoad, 500);
    EXPECT_EQ(plan.phases[1].params.cpuWorkMs, 1.5);
    EXPECT_EQ(plan.phases[1].params.capFps, 0);
    EXPECT_EQ(plan.phases[1].params.alloc.kind, AllocSpec::Kind::Churn);
    ASSERT_EQ(plan.hitches.size(), 1u);
    EXPECT_EQ(plan.hitches[0], (Hitch{3, 40}));  // phase-relative 1 s + phase start 2 s
    ASSERT_EQ(plan.bursts.size(), 1u);
    EXPECT_EQ(plan.bursts[0], (IoBurst{2.5, 16}));
}

TEST(RendererScenario, CommandLineDurationShortensTheRun) {
    auto r = parseScenario(doc(R"([{"duration_s":10}])"), {"--duration-s", "3"});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().plan.durationS, 3);
    EXPECT_EQ(r.value().plan.phases[0].name, "phase0");
}

TEST(RendererScenario, TotalDurationIsCapped) {
    auto r = parseScenario(doc(R"([{"duration_s":1500},{"duration_s":1500}])"));
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().plan.durationS, limits::kMaxDurationS);
}

TEST(RendererScenario, PhaseValuesAreClampedLikeTheCommandLine) {
    auto r = parseScenario(doc(R"([{"duration_s":0.01,"gpu_load":1e12,"worker_threads":999,"cap_fps":5000,"hitches":[{"t_s":1,"ms":99999}]}])"));
    ASSERT_TRUE(r.ok());
    const auto& p = r.value().plan.phases[0];
    EXPECT_EQ(p.endS - p.startS, limits::kMinPhaseDurationS);
    EXPECT_EQ(p.params.gpuLoad, limits::kMaxGpuLoad);
    EXPECT_EQ(p.params.workerThreads, limits::kMaxWorkerThreads);
    EXPECT_EQ(p.params.capFps, limits::kMaxCapFps);
    EXPECT_EQ(r.value().plan.hitches[0].ms, limits::kMaxHitchMs);
    EXPECT_FALSE(r.value().notes.empty());
}

TEST(RendererScenario, PhaseCountIsCapped) {
    std::string phases = "[";
    for (std::size_t i = 0; i < limits::kMaxPhases + 5; ++i) phases += std::string(i ? "," : "") + R"({"duration_s":0.1})";
    phases += "]";
    auto r = parseScenario(doc(phases));
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().plan.phases.size(), limits::kMaxPhases);
}

TEST(RendererScenario, RejectsBadDocuments) {
    const std::vector<std::string> bad = {
        R"({"schema":"wrong/1","phases":[{"duration_s":1}]})",
        R"({"phases":[{"duration_s":1}]})",
        R"({"schema":"ludoris.renderer_scenario/1.0"})",
        R"({"schema":"ludoris.renderer_scenario/1.0","phases":[]})",
        R"({"schema":"ludoris.renderer_scenario/1.0","phases":[{"duration_s":1}],"extra":1})",
        doc(R"([{"name":"x"}])"),                                  // no duration
        doc(R"([{"duration_s":"1"}])"),                            // wrong type
        doc(R"([{"duration_s":1,"unknown":1}])"),                  // unknown key
        doc(R"([{"duration_s":1,"name":"has space"}])"),           // bad name
        doc(R"([{"duration_s":1,"name":""}])"),
        doc(R"([{"duration_s":1,"alloc":"nope"}])"),
        doc(R"([{"duration_s":1,"hitches":[{"t_s":1}]}])"),
        doc(R"([{"duration_s":1,"hitches":[{"t_s":1,"ms":2,"x":3}]}])"),
        doc(R"([{"duration_s":1,"io_bursts":[{"t_s":1,"mb":"a"}]}])"),
        doc(R"([5])"),
        R"([1,2])",
    };
    for (const auto& j : bad) {
        Notes notes;
        auto r = parseScenarioJson(j, notes);
        EXPECT_FALSE(r.ok()) << j;
    }
}

TEST(RendererScenario, BurstsInScenarioStillNeedAnIoDir) {
    auto r = parseScenario(doc(R"([{"duration_s":2,"io_bursts":[{"t_s":1,"mb":8}]}])"));
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::InvalidArgument);
}
