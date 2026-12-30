#include "capture/sensors/sensor_sampler.h"

#include "scripted_sources.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <thread>

namespace ludoris::capture {
namespace {

using namespace sensortest;
using namespace std::chrono_literals;

constexpr const char* kKey = "pci:0000:01:00.0";

struct Rig {
    std::shared_ptr<ScriptedSources> src = std::make_shared<ScriptedSources>();
    CollectingSink sink;
    SessionClock clock = SessionClock::start();
    std::vector<std::pair<std::string, nlohmann::json>> attributions;
    std::mutex attrMu;
    ProviderContext ctx;

    Rig() {
        src->info.adapters = {nvidiaCard(kKey, 0x156A2)};
        src->info.selected = Measured<AdapterIdentity>::ok(src->info.adapters[0]);
        src->info.diskNumber = Measured<int>::ok(0);
        src->info.volume = "C:";
        const auto none = Measured<double>::missing(MetricStatus::NotCollected, "scripted: no reading");
        src->pdh.disk = DiskPdhReading{none, none, none, none};
        src->pdh.gpuEngine.status = MetricStatus::Ok;
        ctx.process.pid = 77;
        ctx.clock = &clock;
        ctx.sink = &sink;
        ctx.adapterKey = kKey;
        ctx.onAttribution = [this](const std::string& s, const nlohmann::json& e) {
            std::scoped_lock l(attrMu);
            attributions.emplace_back(s, e);
        };
    }
};

DWORD handleCount() {
    DWORD n = 0;
    GetProcessHandleCount(GetCurrentProcess(), &n);
    return n;
}

TEST(SensorSamplerTest, NameAndDefaultInterval) {
    SensorSampler s(std::make_shared<ScriptedSources>());
    EXPECT_EQ(s.name(), "sensors");
    EXPECT_EQ(s.versions()["provider"], "sensors");
}

TEST(SensorSamplerTest, StartRejectsMissingSinkOrClockAndDoubleStart) {
    Rig r;
    SensorSampler s(r.src);
    ProviderContext bad = r.ctx;
    bad.sink = nullptr;
    EXPECT_FALSE(s.start(bad).ok());
    bad = r.ctx;
    bad.clock = nullptr;
    EXPECT_FALSE(s.start(bad).ok());
    r.ctx.sampleIntervalMs = 100;
    ASSERT_TRUE(s.start(r.ctx).ok());
    const auto again = s.start(r.ctx);
    ASSERT_FALSE(again.ok());
    EXPECT_EQ(again.error().code, ErrorCode::InvalidState);
    (void)s.stop();
    SensorSampler none(nullptr);
    EXPECT_FALSE(none.start(r.ctx).ok());
}

TEST(SensorSamplerTest, TicksArePacedAtTheRequestedIntervalWithoutDrift) {
    Rig r;
    r.ctx.sampleIntervalMs = 100;
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(2300ms);
    const auto report = s.stop();
    const auto gauges = r.sink.byMetric("memory.system.available_bytes");
    ASSERT_GE(gauges.size(), 20u) << "about 23 ticks expected in 2.3 s";
    ASSERT_LE(gauges.size(), 25u);
    const double base = static_cast<double>(gauges[0].intervalEnd.value);
    double worst = 0;
    for (std::size_t k = 0; k < gauges.size(); ++k) {
        const double offsetMs = (static_cast<double>(gauges[k].intervalEnd.value) - base) / 1e6 - 100.0 * static_cast<double>(k);
        worst = std::max(worst, std::abs(offsetMs));
    }
    EXPECT_LT(worst, 25.0) << "every tick lands within 25 ms of its absolute deadline (no accumulated drift)";
    // Each interval starts where the previous one ended.
    for (std::size_t k = 1; k < gauges.size(); ++k) EXPECT_EQ(gauges[k].intervalStart.value, gauges[k - 1].intervalEnd.value);
    EXPECT_EQ(report.detail["missed_ticks"], 0);
    EXPECT_EQ(report.detail["ticks"].get<std::int64_t>(), static_cast<std::int64_t>(gauges.size()));
    expectValueIffOk(r.sink.samples());
}

TEST(SensorSamplerTest, StopJoinsPromptlyEvenWithALongInterval) {
    Rig r;
    r.ctx.sampleIntervalMs = 30'000;
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(150ms);   // the first (priming) tick has run; the thread now waits for 30 s
    const auto t0 = std::chrono::steady_clock::now();
    const auto report = s.stop();
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    EXPECT_LT(ms, 500.0);
    EXPECT_EQ(report.detail["ticks"], 1);
    EXPECT_EQ(r.src->closes, 1);
    EXPECT_EQ(r.src->opens, 1);
    EXPECT_FALSE(report.released.empty());
}

TEST(SensorSamplerTest, StopIsIdempotentAndASamplerCanRestart) {
    Rig r;
    r.ctx.sampleIntervalMs = 50;
    SensorSampler s(r.src);
    EXPECT_FALSE(s.stop().detail["running"].get<bool>());
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(120ms);
    EXPECT_TRUE(s.stop().detail["running"].get<bool>());
    EXPECT_FALSE(s.stop().detail["running"].get<bool>());
    const std::size_t first = r.sink.size();
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(120ms);
    (void)s.stop();
    EXPECT_GT(r.sink.size(), first);
}

TEST(SensorSamplerTest, DestructorStopsARunningSampler) {
    Rig r;
    r.ctx.sampleIntervalMs = 50;
    {
        SensorSampler s(r.src);
        ASSERT_TRUE(s.start(r.ctx).ok());
        std::this_thread::sleep_for(80ms);
    }
    EXPECT_EQ(r.src->closes, 1);
}

TEST(SensorSamplerTest, NoLeakedHandlesOrThreadsAfterRepeatedRuns) {
    Rig r;
    r.ctx.sampleIntervalMs = 20;
    {   // warm-up so lazily created process-wide handles do not count
        SensorSampler s(r.src);
        ASSERT_TRUE(s.start(r.ctx).ok());
        std::this_thread::sleep_for(60ms);
        (void)s.stop();
    }
    const DWORD before = handleCount();
    for (int i = 0; i < 10; ++i) {
        SensorSampler s(r.src);
        ASSERT_TRUE(s.start(r.ctx).ok());
        std::this_thread::sleep_for(50ms);
        (void)s.stop();
    }
    EXPECT_EQ(handleCount(), before);
}

TEST(SensorSamplerTest, ScriptedReadingsFlowThroughWithDeltasAndIntervals) {
    Rig r;
    r.ctx.sampleIntervalMs = 100;
    r.src->logical = 4;
    // Each tick the scripted process burns exactly one more second of CPU than the previous tick per wall second elapsed:
    // the CPU time advances by 0.1 s per 100 ms tick, i.e. one core equivalent.
    r.src->beforeTick = [](ScriptedSources& s, int tick) {
        s.procCpu = Measured<ProcessCpuTimes>::ok({0, static_cast<std::uint64_t>(tick) * 1'000'000ULL});   // 0.1 s of user time per tick
    };
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(800ms);
    (void)s.stop();
    const auto cores = r.sink.byMetric("cpu.process.cores");
    ASSERT_GE(cores.size(), 4u);
    for (const auto& c : cores) {
        ASSERT_EQ(c.status, MetricStatus::Ok);
        const double seconds = static_cast<double>(c.intervalEnd.value - c.intervalStart.value) / 1e9;
        EXPECT_NEAR(*c.value, 0.1 / seconds, 1e-6) << "cores = CPU seconds / interval seconds";
        EXPECT_NEAR(*c.value, 1.0, 0.25);
        EXPECT_EQ(c.entityId, "77");
    }
}

TEST(SensorSamplerTest, AttributionCallbackFiresOnChangeAndAtStop) {
    Rig r;
    r.ctx.sampleIntervalMs = 50;
    r.src->info.adapters = {nvidiaCard(kKey, 0x156A2), amdIgpu("pci:0000:6c:00.0", 0x1896A)};
    r.src->info.selected = Measured<AdapterIdentity>::ok(r.src->info.adapters[0]);
    r.src->beforeTick = [](ScriptedSources& s, int) {
        s.pdh.gpuEngine.items = {{engineInstance(77, 0x1896A, 0, "3D"), okD(33)}};   // only the iGPU renders
    };
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(450ms);
    const auto report = s.stop();
    std::scoped_lock l(r.attrMu);
    ASSERT_GE(r.attributions.size(), 2u);
    EXPECT_EQ(r.attributions.front().first, "not_nvidia");
    EXPECT_FALSE(r.attributions.front().second["final"].get<bool>());
    EXPECT_EQ(r.attributions.back().first, "not_nvidia");
    EXPECT_TRUE(r.attributions.back().second["final"].get<bool>()) << "the final evaluation is always delivered";
    EXPECT_EQ(report.detail["attribution"]["status"], "not_nvidia");
}

TEST(SensorSamplerTest, ReportCarriesStatusCountsAndCosts) {
    Rig r;
    r.ctx.sampleIntervalMs = 50;
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(300ms);
    const auto report = s.stop();
    const auto& d = report.detail;
    EXPECT_GT(d["samples_total"].get<std::int64_t>(), 0);
    EXPECT_TRUE(d["samples_by_status"].contains("ok"));
    EXPECT_TRUE(d["samples_by_status"].contains("not_collected") || d["samples_by_status"].contains("unsupported"));
    EXPECT_GE(d["max_sampling_duration_ms"].get<double>(), d["median_sampling_duration_ms"].get<double>());
    EXPECT_GE(d["sampler_thread_cpu_seconds"].get<double>(), 0.0);
    EXPECT_GE(d["total_sampling_duration_ms"].get<double>(), d["max_sampling_duration_ms"].get<double>());
    std::int64_t sum = 0;
    for (const auto& [k, v] : d["samples_by_status"].items()) sum += v.get<std::int64_t>();
    EXPECT_EQ(sum, d["samples_total"].get<std::int64_t>());
    EXPECT_EQ(d["samples_total"].get<std::int64_t>(), static_cast<std::int64_t>(r.sink.size()));
}

TEST(SensorSamplerTest, AnOverlongTickCountsMissedDeadlinesAndReanchors) {
    Rig r;
    r.ctx.sampleIntervalMs = 50;
    r.src->beforeTick = [](ScriptedSources&, int tick) {
        if (tick == 2) std::this_thread::sleep_for(260ms);   // overruns about five deadlines
    };
    SensorSampler s(r.src);
    ASSERT_TRUE(s.start(r.ctx).ok());
    std::this_thread::sleep_for(900ms);
    const auto report = s.stop();
    const auto missed = report.detail["missed_ticks"].get<std::int64_t>();
    EXPECT_GE(missed, 4);
    EXPECT_LE(missed, 7);
    const auto gauges = r.sink.byMetric("memory.system.available_bytes");
    for (std::size_t k = 1; k < gauges.size(); ++k) EXPECT_GT(gauges[k].intervalEnd.value, gauges[k - 1].intervalEnd.value);
}

}  // namespace
}  // namespace ludoris::capture
