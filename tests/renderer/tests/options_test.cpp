#include "options.h"

#include "renderer_limits.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::renderer;

namespace {
Result<RendererOptions> parse(std::initializer_list<const char*> a) {
    std::vector<std::string> v;
    for (const char* s : a) v.emplace_back(s);
    return parseCommandLine(v);
}
}  // namespace

TEST(RendererOptions, Defaults) {
    auto r = parse({});
    ASSERT_TRUE(r.ok());
    const auto& o = r.value();
    EXPECT_EQ(o.mode, Mode::Run);
    EXPECT_EQ(o.width, 1280);
    EXPECT_EQ(o.height, 720);
    EXPECT_EQ(o.adapter.vendor, VendorFilter::Any);
    EXPECT_FALSE(o.adapter.luid.has_value());
    ASSERT_EQ(o.plan.phases.size(), 1u);
    EXPECT_EQ(o.plan.phases[0].name, "main");
    EXPECT_EQ(o.plan.durationS, limits::kDefaultDurationS);
    EXPECT_EQ(o.plan.phases[0].params, WorkloadParams{});
    EXPECT_TRUE(o.groundTruth.empty());
}

TEST(RendererOptions, FullCommandLine) {
    auto r = parse({"--adapter-vendor", "amd", "--width", "1920", "--height=1080", "--render-scale", "0.5", "--present-interval", "1",
                    "--cap-fps", "60", "--duration-s", "4", "--seed", "42", "--gpu-load", "300", "--cpu-work-ms", "2.5", "--worker-threads", "3",
                    "--worker-load-ms", "5", "--io-dir", "C:\\temp\\x", "--io-burst", "1:64,2:128", "--hitch", "1.5:50", "--alloc",
                    "churn:100", "--ground-truth", "C:\\temp\\gt.csv"});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << r.error().technicalDetail;
    const auto& o = r.value();
    EXPECT_EQ(o.adapter.vendor, VendorFilter::Amd);
    EXPECT_EQ(o.width, 1920);
    EXPECT_EQ(o.height, 1080);
    EXPECT_EQ(o.seed, 42u);
    const auto& p = o.plan.phases[0].params;
    EXPECT_EQ(p.renderScale, 0.5);
    EXPECT_EQ(p.presentInterval, 1);
    EXPECT_EQ(p.capFps, 60);
    EXPECT_EQ(p.gpuLoad, 300);
    EXPECT_EQ(p.cpuWorkMs, 2.5);
    EXPECT_EQ(p.workerThreads, 3);
    EXPECT_EQ(p.workerLoadMs, 5);
    EXPECT_EQ(p.alloc.kind, AllocSpec::Kind::Churn);
    EXPECT_EQ(o.plan.durationS, 4);
    EXPECT_EQ(o.plan.phases[0].endS, 4);
    ASSERT_EQ(o.plan.bursts.size(), 2u);
    EXPECT_EQ(o.plan.fixtureMb(), 128u);
    ASSERT_EQ(o.plan.hitches.size(), 1u);
    EXPECT_EQ(o.ioDir.filename(), "x");
    EXPECT_EQ(o.groundTruth.filename(), "gt.csv");
}

TEST(RendererOptions, EveryLimitIsClamped) {
    auto r = parse({"--width", "99999", "--height", "1", "--render-scale", "9", "--present-interval", "7", "--cap-fps", "50000", "--duration-s", "99999",
                    "--gpu-load", "99999999999", "--cpu-work-ms", "99999", "--worker-threads", "1000", "--worker-load-ms", "500", "--alloc", "retain:1:99999"});
    ASSERT_TRUE(r.ok());
    const auto& o = r.value();
    EXPECT_EQ(o.width, limits::kMaxWidth);
    EXPECT_EQ(o.height, limits::kMinWindow);
    EXPECT_EQ(o.plan.durationS, limits::kMaxDurationS);
    const auto& p = o.plan.phases[0].params;
    EXPECT_EQ(p.renderScale, limits::kMaxRenderScale);
    EXPECT_EQ(p.presentInterval, 1);
    EXPECT_EQ(p.capFps, limits::kMaxCapFps);
    EXPECT_EQ(p.gpuLoad, limits::kMaxGpuLoad);
    EXPECT_EQ(p.cpuWorkMs, limits::kMaxCpuWorkMs);
    EXPECT_EQ(p.workerThreads, limits::kMaxWorkerThreads);
    EXPECT_EQ(p.workerLoadMs, limits::kWorkerTickMs);
    EXPECT_EQ(p.alloc.capMb, limits::kMaxRetainCapMb);
    EXPECT_GE(o.notes.size(), 10u);
}

TEST(RendererOptions, LowerLimitsAreClamped) {
    auto r = parse({"--duration-s", "0.001", "--render-scale", "0.01", "--cap-fps", "0.2", "--gpu-load", "-5", "--present-interval", "-1"});
    ASSERT_TRUE(r.ok());
    const auto& p = r.value().plan.phases[0].params;
    EXPECT_EQ(r.value().plan.durationS, limits::kMinDurationS);
    EXPECT_EQ(p.renderScale, limits::kMinRenderScale);
    EXPECT_EQ(p.capFps, 1.0);
    EXPECT_EQ(p.gpuLoad, 0);
    EXPECT_EQ(p.presentInterval, 0);
}

TEST(RendererOptions, CapFpsZeroMeansUncapped) {
    auto r = parse({"--cap-fps", "0"});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().plan.phases[0].params.capFps, 0);
    EXPECT_TRUE(r.value().notes.empty());
}

TEST(RendererOptions, InvalidUsageIsRejected) {
    const std::vector<std::vector<const char*>> bad = {
        {"--bogus"},
        {"positional"},
        {"-w", "5"},
        {"--width"},
        {"--width", "--height", "5"},
        {"--width", "abc"},
        {"--width", "1.5"},
        {"--width", "5", "--width", "6"},
        {"--adapter-vendor", "intel"},
        {"--adapter-luid", "zz"},
        {"--adapter-index", "-1"},
        {"--adapter-luid", "1", "--adapter-index", "0"},
        {"--list-adapters=1"},
        {"--list-adapters", "--print-adapter-only"},
        {"--seed", "-3"},
        {"--cap-fps", "nan"},
        {"--hitch", "1"},
        {"--io-burst", "1:5"},  // needs --io-dir
        {"--alloc", "bad"},
        {"--ground-truth", ""},
        {"--scenario", "{not json"},
        {"--scenario", "C:\\definitely\\missing\\file.json"},
    };
    for (const auto& a : bad) {
        std::vector<std::string> v(a.begin(), a.end());
        auto r = parseCommandLine(v);
        ASSERT_FALSE(r.ok()) << (a.empty() ? "" : a[0]);
        EXPECT_EQ(r.error().code, ErrorCode::InvalidArgument) << a[0];
    }
}

TEST(RendererOptions, ModesAndAdapterSelectors) {
    EXPECT_EQ(parse({"--list-adapters"}).value().mode, Mode::ListAdapters);
    EXPECT_EQ(parse({"--print-adapter-only", "--adapter-vendor", "nvidia"}).value().mode, Mode::PrintAdapterOnly);
    EXPECT_EQ(parse({"--help"}).value().mode, Mode::Help);
    auto l = parse({"--adapter-luid", "0x1F40A"});
    ASSERT_TRUE(l.ok());
    EXPECT_EQ(*l.value().adapter.luid, 0x1F40Au);
    auto i = parse({"--adapter-index", "1"});
    ASSERT_TRUE(i.ok());
    EXPECT_EQ(*i.value().adapter.index, 1);
}

TEST(RendererOptions, PhaseLookup) {
    RunPlan plan;
    plan.phases = {Phase{"a", 0, 2, {}}, Phase{"b", 2, 5, {}}};
    plan.durationS = 5;
    EXPECT_EQ(plan.phaseAt(0).name, "a");
    EXPECT_EQ(plan.phaseAt(1.99).name, "a");
    EXPECT_EQ(plan.phaseAt(2.0).name, "b");
    EXPECT_EQ(plan.phaseAt(99).name, "b");
}

TEST(RendererOptions, ObservationSwitches) {
    auto r = parse({"--thread-names", "--wake-chain", "--load-dll", "1.5", "--runtime-shaders", "40@2", "--alloc", "arena:512:64"});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << r.error().technicalDetail;
    const auto& o = r.value();
    EXPECT_TRUE(o.threadNames);
    EXPECT_TRUE(o.wakeChain);
    ASSERT_TRUE(o.loadDllAtS.has_value());
    EXPECT_EQ(*o.loadDllAtS, 1.5);
    ASSERT_TRUE(o.runtimeShaders.has_value());
    EXPECT_EQ(*o.runtimeShaders, (RuntimeShaders{40, 2.0}));
    const auto& alloc = o.plan.phases[0].params.alloc;
    EXPECT_EQ(alloc.kind, AllocSpec::Kind::Arena);
    EXPECT_EQ(alloc.reserveMb, 512);
    EXPECT_EQ(alloc.commitMbPerSec, 64);
}

TEST(RendererOptions, ObservationSwitchesAreOffByDefaultAndBounded) {
    const auto plain = parse({});
    ASSERT_TRUE(plain.ok());
    EXPECT_FALSE(plain.value().threadNames);
    EXPECT_FALSE(plain.value().wakeChain);
    EXPECT_FALSE(plain.value().loadDllAtS.has_value());
    EXPECT_FALSE(plain.value().runtimeShaders.has_value());

    const auto clamped = parse({"--runtime-shaders", "100000@1", "--alloc", "arena:999999:999999"});
    ASSERT_TRUE(clamped.ok());
    EXPECT_EQ(clamped.value().runtimeShaders->count, limits::kMaxRuntimeShaders);
    EXPECT_EQ(clamped.value().plan.phases[0].params.alloc.reserveMb, limits::kMaxArenaReserveMb);
    EXPECT_EQ(clamped.value().plan.phases[0].params.alloc.commitMbPerSec, limits::kMaxArenaCommitMbPerSec);
    EXPECT_FALSE(clamped.value().notes.empty());

    EXPECT_FALSE(parse({"--runtime-shaders", "40"}).ok());
    EXPECT_FALSE(parse({"--alloc", "arena:64"}).ok());
}
