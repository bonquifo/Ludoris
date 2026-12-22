// Real smoke tests: launch the built ludoris-test-renderer.exe (the only program these tests ever start) in a
// kill-on-close job object, then check its startup JSON, exit behavior and ground-truth CSV against external facts.
// Needs a desktop session and a GPU. Label: renderer_real.
#include "renderer_process.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <set>

using namespace std::chrono_literals;
using ludoris::testing::RendererProcess;
using ludoris::testing::TempDir;
using ludoris::testing::TruthRow;

namespace {

std::string u8(const std::filesystem::path& p) { return ludoris::pathToUtf8(p); }

constexpr std::uint32_t kVendorNvidia = 0x10DE;
constexpr std::uint32_t kVendorAmd = 0x1002;

nlohmann::json listAdapters() {
    const auto r = ludoris::testing::runToCompletion({"--list-adapters"});
    EXPECT_TRUE(r.started);
    EXPECT_EQ(r.exitCode.value_or(999), 0u) << r.err;
    auto j = nlohmann::json::parse(r.out, nullptr, false);
    EXPECT_FALSE(j.is_discarded()) << r.out;
    return j;
}

// First non-software adapter of a vendor, or null.
nlohmann::json findVendor(const nlohmann::json& adapters, std::uint32_t vendor) {
    for (const auto& a : adapters["adapters"])
        if (a["vendorId"].get<std::uint32_t>() == vendor && !a["software"].get<bool>()) return a;
    return nullptr;
}

struct RendererRun {
    std::vector<TruthRow> rows;
    nlohmann::json startup;
    DWORD exitCode = 999;
    double cpuSeconds = 0;
    double peakWorkingSetMb = 0;
    double wallSeconds = 0;
    std::string err;
};

// Runs the renderer to its own exit with a ground-truth file; fails the calling test (via gtest) on launch/timeouts.
RendererRun runWithTruth(std::vector<std::string> args, const TempDir& dir, std::chrono::milliseconds timeout = 40s) {
    RendererRun run;
    const auto csv = dir / L"truth.csv";
    args.push_back("--ground-truth");
    args.push_back(u8(csv));
    RendererProcess p;
    std::string error;
    EXPECT_TRUE(p.start(args, &error)) << error;
    const auto t0 = std::chrono::steady_clock::now();
    auto startup = p.waitStartupJson();
    EXPECT_TRUE(startup.has_value()) << "no startup JSON; stderr: " << p.stderrText();
    if (startup) run.startup = *startup;
    const auto code = p.waitExit(timeout);
    EXPECT_TRUE(code.has_value()) << "renderer did not exit by itself";
    run.wallSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (code) run.exitCode = *code;
    run.err = p.stderrText();
    run.cpuSeconds = p.cpuSeconds();
    run.peakWorkingSetMb = p.peakWorkingSetMb();
    run.rows = ludoris::testing::readGroundTruth(csv);
    return run;
}

double ms(std::int64_t ticks) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(ludoris::testing::qpcFreqTicks()); }

}  // namespace

TEST(RendererReal, CappedRunMatchesItsOwnGroundTruth) {
    TempDir dir("rend");
    const std::int64_t before = ludoris::testing::qpcNowTicks();
    const RendererRun run = runWithTruth({"--duration-s", "4", "--cap-fps", "60"}, dir);
    const std::int64_t after = ludoris::testing::qpcNowTicks();
    ASSERT_EQ(run.exitCode, 0u) << run.err;

    // Startup JSON: a harness learns the adapter and the clock from this one line.
    const auto& j = run.startup;
    EXPECT_EQ(j["schema"], "ludoris.renderer/1.0");
    EXPECT_GT(j["pid"].get<std::uint32_t>(), 0u);
    EXPECT_EQ(j["width"], 1280);
    EXPECT_EQ(j["height"], 720);
    EXPECT_EQ(j["qpcFrequency"].get<std::int64_t>(), ludoris::testing::qpcFreqTicks());
    EXPECT_GE(j["startQpc"].get<std::int64_t>(), before);
    EXPECT_LE(j["startQpc"].get<std::int64_t>(), after);
    ASSERT_TRUE(j["adapter"].is_object());
    EXPECT_FALSE(j["adapter"]["name"].get<std::string>().empty());
    EXPECT_GT(j["adapter"]["vendorId"].get<std::uint32_t>(), 0u);
    EXPECT_EQ(j["adapter"]["luid"].get<std::string>().size(), 16u);
    EXPECT_GE(j["adapter"]["index"].get<int>(), 0);

    // Ground truth: ~240 frames at 60 fps over 4 s, steady 16.667 ms median interval.
    EXPECT_GE(run.rows.size(), static_cast<std::size_t>(240 * 0.97));
    EXPECT_LE(run.rows.size(), static_cast<std::size_t>(240 * 1.03 + 1));
    const double median = ludoris::testing::medianIntervalMs(run.rows);
    EXPECT_NEAR(median, 1000.0 / 60.0, 1000.0 / 60.0 * 0.02) << "median before-present interval (ms)";
    for (std::size_t i = 0; i < run.rows.size(); ++i) {
        EXPECT_EQ(run.rows[i].frame, static_cast<std::int64_t>(i));
        EXPECT_LE(run.rows[i].before, run.rows[i].after);
        EXPECT_EQ(run.rows[i].phase, "main");
        EXPECT_TRUE(run.rows[i].marker.empty());
        if (i > 0) EXPECT_GT(run.rows[i].before, run.rows[i - 1].before);
    }
    // Timeline: first frame near startQpc, last frame near startQpc + 4 s.
    const std::int64_t start = j["startQpc"].get<std::int64_t>();
    EXPECT_LT(ms(run.rows.front().before - start), 500.0);
    EXPECT_NEAR(ms(run.rows.back().before - start), 4000.0, 100.0);
    EXPECT_LT(run.wallSeconds, 15.0);
    std::cout << "[measured] frames=" << run.rows.size() << " median_interval_ms=" << median << " adapter=" << j["adapter"]["name"] << "\n";
}

TEST(RendererReal, CsvHeaderMatchesTheSpec) {
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--duration-s", "1", "--cap-fps", "30"}, dir);
    ASSERT_EQ(run.exitCode, 0u);
    std::ifstream in(dir / L"truth.csv");
    std::string header;
    std::getline(in, header);
    EXPECT_EQ(header, "frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker");
}

TEST(RendererReal, UncappedRunExitsAtDurationAndRendersFast) {
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--duration-s", "2"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_GT(run.rows.size(), 100u);  // far more than any display refresh would allow with a 60 fps cap
    EXPECT_LT(run.wallSeconds, 12.0);
}

TEST(RendererReal, ListAdaptersReportsThisHost) {
    const auto j = listAdapters();
    ASSERT_FALSE(j.is_discarded());
    EXPECT_EQ(j["schema"], "ludoris.renderer_adapters/1.0");
    ASSERT_TRUE(j["adapters"].is_array());
    ASSERT_GE(j["adapters"].size(), 1u);
    std::set<std::string> luids;
    for (const auto& a : j["adapters"]) {
        EXPECT_EQ(a["luid"].get<std::string>().size(), 16u);
        luids.insert(a["luid"].get<std::string>());
    }
    EXPECT_EQ(luids.size(), j["adapters"].size());
}

TEST(RendererReal, VendorSelectionPicksTheRequestedGpu) {
    const auto adapters = listAdapters();
    ASSERT_FALSE(adapters.is_discarded());
    bool ranAny = false;
    for (const auto& [vendorName, vendorId] : {std::pair{"nvidia", kVendorNvidia}, std::pair{"amd", kVendorAmd}}) {
        const auto expected = findVendor(adapters, vendorId);
        if (expected.is_null()) {
            std::cout << "[  SKIPPED ] no " << vendorName << " adapter on this host\n";
            continue;
        }
        ranAny = true;
        const auto r = ludoris::testing::runToCompletion({"--print-adapter-only", "--adapter-vendor", vendorName});
        ASSERT_EQ(r.exitCode.value_or(999), 0u) << r.err;
        const auto j = nlohmann::json::parse(r.out, nullptr, false);
        ASSERT_FALSE(j.is_discarded()) << r.out;
        EXPECT_EQ(j["adapter"]["vendorId"].get<std::uint32_t>(), vendorId) << vendorName;
        EXPECT_EQ(j["adapter"]["luid"], expected["luid"]) << vendorName;
        EXPECT_EQ(j["adapter"]["index"], expected["index"]) << vendorName;

        // The same adapter is reachable by LUID and by index.
        const auto byLuid = ludoris::testing::runToCompletion({"--print-adapter-only", "--adapter-luid", expected["luid"].get<std::string>()});
        EXPECT_EQ(byLuid.exitCode.value_or(999), 0u) << byLuid.err;
        EXPECT_EQ(nlohmann::json::parse(byLuid.out)["adapter"]["name"], expected["name"]);
        const auto byIndex = ludoris::testing::runToCompletion({"--print-adapter-only", "--adapter-index", std::to_string(expected["index"].get<int>())});
        EXPECT_EQ(byIndex.exitCode.value_or(999), 0u) << byIndex.err;
        EXPECT_EQ(nlohmann::json::parse(byIndex.out)["adapter"]["luid"], expected["luid"]);
    }
    if (!ranAny) GTEST_SKIP() << "neither an NVIDIA nor an AMD adapter is present";
}

TEST(RendererReal, RendersOnTheAmdIgpuWhenPresent) {
    const auto adapters = listAdapters();
    const auto amd = findVendor(adapters, kVendorAmd);
    if (amd.is_null()) GTEST_SKIP() << "no AMD adapter on this host";
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--adapter-vendor", "amd", "--duration-s", "3", "--cap-fps", "60"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_EQ(run.startup["adapter"]["vendorId"].get<std::uint32_t>(), kVendorAmd);
    EXPECT_EQ(run.startup["adapter"]["luid"], amd["luid"]);
    EXPECT_GE(run.rows.size(), static_cast<std::size_t>(180 * 0.9));
}

TEST(RendererReal, RendersOnTheNvidiaGpuWhenPresent) {
    const auto adapters = listAdapters();
    const auto nv = findVendor(adapters, kVendorNvidia);
    if (nv.is_null()) GTEST_SKIP() << "no NVIDIA adapter on this host";
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--adapter-vendor", "nvidia", "--duration-s", "2", "--cap-fps", "60"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_EQ(run.startup["adapter"]["vendorId"].get<std::uint32_t>(), kVendorNvidia);
    EXPECT_EQ(run.startup["adapter"]["luid"], nv["luid"]);
    EXPECT_GE(run.rows.size(), static_cast<std::size_t>(120 * 0.9));
}

TEST(RendererReal, UnknownAdapterExitsWithRuntimeError) {
    const auto r = ludoris::testing::runToCompletion({"--print-adapter-only", "--adapter-luid", "deadbeef"});
    EXPECT_EQ(r.exitCode.value_or(999), 3u);
    EXPECT_TRUE(r.out.empty());
    EXPECT_FALSE(r.err.empty());
}

TEST(RendererReal, HitchAndCpuWorkAppearInTheGroundTruth) {
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--duration-s", "3", "--cap-fps", "60", "--cpu-work-ms", "4", "--hitch", "1:80,2:40"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    const std::int64_t start = run.startup["startQpc"].get<std::int64_t>();

    std::vector<const TruthRow*> hitchRows;
    for (const auto& r : run.rows) {
        if (r.marker.rfind("hitch:", 0) == 0) hitchRows.push_back(&r);
        // Every frame carries the 4 ms of busy work (QPC-timed, so never less than requested).
        EXPECT_GE(r.cpuMs, 3.9) << "frame " << r.frame;
    }
    ASSERT_EQ(hitchRows.size(), 2u);
    EXPECT_EQ(hitchRows[0]->marker, "hitch:80");
    EXPECT_EQ(hitchRows[1]->marker, "hitch:40");
    EXPECT_GE(hitchRows[0]->cpuMs, 83.9);  // 4 ms work + 80 ms spin
    EXPECT_GE(hitchRows[1]->cpuMs, 43.9);
    EXPECT_NEAR(ms(hitchRows[0]->before - start), 1000.0 + 80.0, 60.0);
    EXPECT_NEAR(ms(hitchRows[1]->before - start), 2000.0 + 40.0, 60.0);
    // The hitch frame's present is visibly late relative to the previous frame.
    const auto idx = static_cast<std::size_t>(hitchRows[0]->frame);
    ASSERT_GT(idx, 0u);
    EXPECT_GE(ms(run.rows[idx].before - run.rows[idx - 1].before), 80.0);
    // Non-hitch frames stay modest: ordinary frames cost ~4 ms of the 16.7 ms budget.
    std::size_t ordinaryOver8ms = 0;
    for (const auto& r : run.rows)
        if (r.marker.empty() && r.cpuMs > 8.0) ++ordinaryOver8ms;
    EXPECT_LE(ordinaryOver8ms, 3u);
}

TEST(RendererReal, CpuWorkRaisesProcessCpu) {
    TempDir dir("rend");
    const RendererRun idle = runWithTruth({"--duration-s", "3", "--cap-fps", "60"}, dir);
    TempDir dir2("rend");
    const RendererRun busy = runWithTruth({"--duration-s", "3", "--cap-fps", "60", "--cpu-work-ms", "8"}, dir2);
    ASSERT_EQ(idle.exitCode, 0u);
    ASSERT_EQ(busy.exitCode, 0u);
    // 8 ms of every 16.7 ms frame for ~3 s is ~1.4 s of CPU on top of the baseline.
    EXPECT_GT(busy.cpuSeconds - idle.cpuSeconds, 0.9) << "idle=" << idle.cpuSeconds << " busy=" << busy.cpuSeconds;
    std::cout << "[measured] cpu_seconds idle=" << idle.cpuSeconds << " cpu-work-ms=8 -> " << busy.cpuSeconds << "\n";
}

TEST(RendererReal, WorkerThreadsRaiseProcessCpu) {
    TempDir dir("rend");
    const RendererRun idle = runWithTruth({"--duration-s", "3", "--cap-fps", "60"}, dir);
    TempDir dir2("rend");
    const RendererRun busy = runWithTruth({"--duration-s", "3", "--cap-fps", "60", "--worker-threads", "3", "--worker-load-ms", "10"}, dir2);
    ASSERT_EQ(busy.exitCode, 0u);
    // 3 workers at 10/20 ms = 1.5 cores for ~3 s = ~4.5 s of CPU.
    EXPECT_GT(busy.cpuSeconds - idle.cpuSeconds, 2.5) << "idle=" << idle.cpuSeconds << " busy=" << busy.cpuSeconds;
    std::cout << "[measured] cpu_seconds idle=" << idle.cpuSeconds << " 3 workers x 10ms -> " << busy.cpuSeconds << "\n";
}

TEST(RendererReal, GpuLoadSlowsUncappedFrames) {
    TempDir dir("rend");
    const RendererRun light = runWithTruth({"--duration-s", "2"}, dir);
    TempDir dir2("rend");
    const RendererRun heavy = runWithTruth({"--duration-s", "2", "--gpu-load", "20000"}, dir2);
    ASSERT_EQ(heavy.exitCode, 0u) << heavy.err;
    ASSERT_GT(light.rows.size(), 0u);
    ASSERT_GT(heavy.rows.size(), 0u);
    EXPECT_LT(heavy.rows.size() * 3, light.rows.size()) << "light=" << light.rows.size() << " heavy=" << heavy.rows.size();
    std::cout << "[measured] uncapped frames in 2 s: no load=" << light.rows.size() << ", --gpu-load 20000=" << heavy.rows.size() << "\n";
}

TEST(RendererReal, RenderScaleAndResolutionAreAccepted) {
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--duration-s", "1", "--cap-fps", "60", "--width", "800", "--height", "450", "--render-scale", "0.5"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_EQ(run.startup["width"], 800);
    EXPECT_EQ(run.startup["height"], 450);
    EXPECT_GE(run.rows.size(), 50u);
}

TEST(RendererReal, MemoryRetainReachesItsCapAndNoMore) {
    TempDir dir("rend");
    const RendererRun base = runWithTruth({"--duration-s", "3", "--cap-fps", "60"}, dir);
    TempDir dir2("rend");
    const RendererRun held = runWithTruth({"--duration-s", "3", "--cap-fps", "60", "--alloc", "retain:6000:200"}, dir2);
    ASSERT_EQ(held.exitCode, 0u) << held.err;
    EXPECT_GT(held.peakWorkingSetMb - base.peakWorkingSetMb, 120.0);
    EXPECT_LT(held.peakWorkingSetMb - base.peakWorkingSetMb, 320.0);  // capped near 200 MB
    std::cout << "[measured] peak working set MB base=" << base.peakWorkingSetMb << " retain:6000:200=" << held.peakWorkingSetMb << "\n";
}

TEST(RendererReal, MemoryChurnRuns) {
    TempDir dir("rend");
    const RendererRun run = runWithTruth({"--duration-s", "2", "--cap-fps", "60", "--alloc", "churn:300"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_GE(run.rows.size(), 100u);
}

TEST(RendererReal, ScenarioPhasesAreRecordedAndPaced) {
    TempDir dir("rend");
    const auto scenario = dir / L"scenario.json";
    ludoris::testing::writeText(scenario,
                                R"({"schema":"ludoris.renderer_scenario/1.0","phases":[
                                     {"name":"slow","duration_s":2,"cap_fps":30},
                                     {"name":"fast","duration_s":2,"cap_fps":60,"cpu_work_ms":2,"hitches":[{"t_s":1,"ms":30}]}]})");
    const RendererRun run = runWithTruth({"--scenario", u8(scenario)}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    std::size_t slow = 0, fast = 0, hitches = 0;
    std::string last;
    std::vector<std::string> order;
    for (const auto& r : run.rows) {
        (r.phase == "slow" ? slow : fast) += (r.phase == "slow" || r.phase == "fast") ? 1 : 0;
        if (r.phase != last) order.push_back(r.phase);
        last = r.phase;
        if (r.marker == "hitch:30") {
            ++hitches;
            EXPECT_EQ(r.phase, "fast");  // phase-relative t=1 s in the second phase = absolute 3 s
        }
    }
    EXPECT_EQ(order, (std::vector<std::string>{"slow", "fast"}));
    EXPECT_NEAR(static_cast<double>(slow), 60.0, 6.0);
    EXPECT_NEAR(static_cast<double>(fast), 120.0, 12.0);
    EXPECT_EQ(hitches, 1u);
}

TEST(RendererReal, IoBurstCreatesReadsAndDeletesTheFixture) {
    TempDir dir("rend");
    const auto ioDir = dir / L"io";
    std::filesystem::create_directories(ioDir);
    RendererProcess p;
    const auto csv = dir / L"truth.csv";
    std::string error;
    ASSERT_TRUE(p.start({"--duration-s", "4", "--cap-fps", "60", "--io-dir", u8(ioDir), "--io-burst", "1:32,2.5:16", "--ground-truth", u8(csv)}, &error)) << error;
    const auto startup = p.waitStartupJson();
    ASSERT_TRUE(startup.has_value()) << p.stderrText();
    // The fixture exists while the renderer runs (sized for the largest burst).
    std::this_thread::sleep_for(300ms);
    std::vector<std::filesystem::path> during;
    for (const auto& e : std::filesystem::directory_iterator(ioDir)) during.push_back(e.path());
    ASSERT_EQ(during.size(), 1u);
    EXPECT_EQ(std::filesystem::file_size(during[0]), 32ull * 1024 * 1024);

    ASSERT_EQ(p.waitExit(30s).value_or(999), 0u) << p.stderrText();
    EXPECT_TRUE(std::filesystem::is_empty(ioDir)) << "fixture left behind after a normal exit";

    // Markers carry the exact QPC of each burst start/end, near the requested times.
    const auto rows = ludoris::testing::readGroundTruth(csv);
    const std::int64_t start = (*startup)["startQpc"].get<std::int64_t>();
    std::vector<std::pair<std::string, std::int64_t>> events;
    for (const auto& r : rows) {
        std::stringstream ss(r.marker);
        std::string m;
        while (std::getline(ss, m, ';')) {
            const auto at = m.find('@');
            ASSERT_NE(at, std::string::npos) << m;
            events.emplace_back(m.substr(0, at), std::stoll(m.substr(at + 1)));
        }
    }
    ASSERT_EQ(events.size(), 4u);
    EXPECT_EQ(events[0].first, "io_start:32MB");
    EXPECT_EQ(events[1].first, "io_end:32MB");
    EXPECT_EQ(events[2].first, "io_start:16MB");
    EXPECT_EQ(events[3].first, "io_end:16MB");
    EXPECT_NEAR(ms(events[0].second - start), 1000.0, 50.0);
    EXPECT_NEAR(ms(events[2].second - start), 2500.0, 50.0);
    EXPECT_GT(events[1].second, events[0].second);
    EXPECT_GT(events[3].second, events[2].second);
    std::cout << "[measured] io burst 32MB took " << ms(events[1].second - events[0].second) << " ms, 16MB took " << ms(events[3].second - events[2].second) << " ms\n";
}

TEST(RendererReal, IoFixtureIsRemovedEvenWhenTheProcessIsKilled) {
    TempDir dir("rend");
    const auto ioDir = dir / L"io";
    std::filesystem::create_directories(ioDir);
    RendererProcess p;
    std::string error;
    ASSERT_TRUE(p.start({"--duration-s", "30", "--cap-fps", "30", "--io-dir", u8(ioDir), "--io-burst", "20:8"}, &error)) << error;
    ASSERT_TRUE(p.waitStartupJson().has_value()) << p.stderrText();
    ASSERT_FALSE(std::filesystem::is_empty(ioDir));
    p.kill();
    ASSERT_TRUE(p.waitExit(10s).has_value());
    EXPECT_TRUE(std::filesystem::is_empty(ioDir)) << "fixture survived a killed renderer";
}

TEST(RendererReal, CloseMessageExitsCleanlyAndFlushesGroundTruth) {
    TempDir dir("rend");
    const auto ioDir = dir / L"io";
    std::filesystem::create_directories(ioDir);
    const auto csv = dir / L"truth.csv";
    RendererProcess p;
    std::string error;
    ASSERT_TRUE(p.start({"--duration-s", "120", "--cap-fps", "60", "--io-dir", u8(ioDir), "--io-burst", "100:8", "--ground-truth", u8(csv)}, &error)) << error;
    ASSERT_TRUE(p.waitStartupJson().has_value()) << p.stderrText();
    std::this_thread::sleep_for(500ms);
    ASSERT_TRUE(p.postToWindow(WM_CLOSE, 0)) << "no visible renderer window";
    const auto code = p.waitExit(10s);
    ASSERT_TRUE(code.has_value()) << "renderer ignored WM_CLOSE";
    EXPECT_EQ(*code, 0u);
    EXPECT_TRUE(std::filesystem::is_empty(ioDir));
    EXPECT_GE(ludoris::testing::readGroundTruth(csv).size(), 20u);
}

TEST(RendererReal, EscapeKeyExitsCleanly) {
    RendererProcess p;
    std::string error;
    ASSERT_TRUE(p.start({"--duration-s", "120", "--cap-fps", "30"}, &error)) << error;
    ASSERT_TRUE(p.waitStartupJson().has_value()) << p.stderrText();
    std::this_thread::sleep_for(300ms);
    ASSERT_TRUE(p.postToWindow(WM_KEYDOWN, VK_ESCAPE));
    const auto code = p.waitExit(10s);
    ASSERT_TRUE(code.has_value()) << "renderer ignored Esc";
    EXPECT_EQ(*code, 0u);
}

TEST(RendererReal, GroundTruthSurvivesAKill) {
    TempDir dir("rend");
    const auto csv = dir / L"truth.csv";
    RendererProcess p;
    std::string error;
    ASSERT_TRUE(p.start({"--duration-s", "60", "--cap-fps", "60", "--ground-truth", u8(csv)}, &error)) << error;
    ASSERT_TRUE(p.waitStartupJson().has_value());
    std::this_thread::sleep_for(2500ms);
    p.kill();
    ASSERT_TRUE(p.waitExit(10s).has_value());
    const auto rows = ludoris::testing::readGroundTruth(csv);
    EXPECT_GE(rows.size(), 60u) << "periodic flush should have saved at least the first second";
}

TEST(RendererReal, InvalidOptionsExitWithCode2AndPrintNothingToStdout) {
    const std::vector<std::vector<std::string>> bad = {
        {"--bogus"},
        {"--width"},
        {"--width", "abc"},
        {"--adapter-vendor", "intel"},
        {"--hitch", "garbage"},
        {"--io-burst", "1:5"},
        {"--alloc", "nope"},
        {"--cap-fps", "nan"},
        {"stray"},
        {"--scenario", "{\"broken\""},
    };
    for (const auto& args : bad) {
        const auto r = ludoris::testing::runToCompletion(args);
        ASSERT_TRUE(r.started) << args[0];
        EXPECT_EQ(r.exitCode.value_or(999), 2u) << args[0];
        EXPECT_TRUE(r.out.empty()) << args[0] << ": " << r.out;
        EXPECT_FALSE(r.err.empty()) << args[0];
    }
}

TEST(RendererReal, OutOfRangeValuesAreClampedNotRejected) {
    TempDir dir("rend");
    // 0.1 s duration is below the 0.5 s minimum; the run must still complete and report the clamp on stderr.
    const RendererRun run = runWithTruth({"--duration-s", "0.1", "--cap-fps", "9999", "--hitch", "0:1"}, dir);
    ASSERT_EQ(run.exitCode, 0u) << run.err;
    EXPECT_NE(run.err.find("clamped"), std::string::npos) << run.err;
    EXPECT_GE(run.wallSeconds, 0.4);
}

TEST(RendererReal, HelpPrintsUsageAndExitsZero) {
    const auto r = ludoris::testing::runToCompletion({"--help"});
    EXPECT_EQ(r.exitCode.value_or(999), 0u);
    EXPECT_NE(r.out.find("--cap-fps"), std::string::npos);
}
