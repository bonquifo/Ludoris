// Real-OS validation of the sensor sampler (label capture_real): samples this very test process, a short-lived helper process,
// and the self-owned ludoris-test-renderer.exe on the RTX 5090 and on the integrated GPU. Needs no elevation. Nothing else is
// ever launched.
#include "capture/sensors/sensor_sampler.h"

#include "inventory/hardware_service.h"
#include "renderer/tests/renderer_process.h"
#include "scripted_sources.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <map>
#include <thread>

namespace ludoris::capture {
namespace {

using namespace std::chrono_literals;
using sensortest::CollectingSink;

inventory::HardwareService& hardware() {
    static inventory::HardwareService svc = inventory::HardwareService::createDefault();
    return svc;
}

struct Adapters {
    std::optional<GpuInfo> rtx;
    std::optional<GpuInfo> igpu;
};
Adapters findAdapters() {
    Adapters a;
    const auto list = hardware().listAdapters();
    if (!list) return a;
    for (const auto& g : list.value()) {
        if (g.isSoftware) continue;
        if (g.isNvidia && g.nvmlIndex && !a.rtx) a.rtx = g;
        if (g.vendorId == 0x1002 && !a.igpu) a.igpu = g;
    }
    return a;
}

UniqueHandle openLimited(std::uint32_t pid) {
    return UniqueHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}

struct RunOutput {
    std::vector<SensorSample> samples;
    ProviderStopReport report;
    std::vector<std::pair<std::string, nlohmann::json>> attributions;
};

class SamplerRun {
public:
    explicit SamplerRun(const SessionClock& clock) : clock_(clock) {}
    // Samples `pid` for `duration` at `intervalMs`, calling `whileRunning` on this thread meanwhile.
    RunOutput sample(HANDLE handle, std::uint32_t pid, const std::string& adapterKey, std::chrono::milliseconds duration, int intervalMs = 1000,
                     const std::function<void()>& whileRunning = {}) {
        RunOutput out;
        CollectingSink sink;
        std::mutex mu;
        SensorSampler sampler(makeSystemSensorSources(hardware()));
        ProviderContext ctx;
        ctx.process.pid = pid;
        ctx.processHandle = handle;
        ctx.clock = &clock_;
        ctx.sink = &sink;
        ctx.adapterKey = adapterKey;
        ctx.sampleIntervalMs = intervalMs;
        ctx.onAttribution = [&](const std::string& s, const nlohmann::json& e) {
            std::scoped_lock l(mu);
            out.attributions.emplace_back(s, e);
        };
        const Status st = sampler.start(ctx);
        EXPECT_TRUE(st.ok()) << (st.ok() ? "" : st.error().userMessage);
        if (!st.ok()) return out;
        if (whileRunning) whileRunning();
        else std::this_thread::sleep_for(duration);
        out.report = sampler.stop();
        out.samples = sink.samples();
        return out;
    }

private:
    const SessionClock& clock_;
};

std::vector<SensorSample> byMetric(const std::vector<SensorSample>& all, const std::string& id) {
    std::vector<SensorSample> v;
    for (const auto& s : all)
        if (s.metricId == id) v.push_back(s);
    return v;
}
std::vector<SensorSample> byPrefix(const std::vector<SensorSample>& all, const std::string& prefix) {
    std::vector<SensorSample> v;
    for (const auto& s : all)
        if (s.metricId.starts_with(prefix)) v.push_back(s);
    return v;
}
double maxOk(const std::vector<SensorSample>& v) {
    double m = -1;
    for (const auto& s : v)
        if (s.status == MetricStatus::Ok && s.value) m = std::max(m, *s.value);
    return m;
}
double medianOk(const std::vector<SensorSample>& v) {
    std::vector<double> x;
    for (const auto& s : v)
        if (s.status == MetricStatus::Ok && s.value) x.push_back(*s.value);
    if (x.empty()) return -1;
    std::sort(x.begin(), x.end());
    return x[x.size() / 2];
}
std::string statusSummary(const std::vector<SensorSample>& v) {
    std::map<std::string, int> c;
    for (const auto& s : v) ++c[nlohmann::json(s.status).get<std::string>()];
    std::string out;
    for (const auto& [k, n] : c) out += k + "=" + std::to_string(n) + " ";
    return out;
}
void printReport(const char* label, const RunOutput& r) {
    const auto& d = r.report.detail;
    std::cout << "[measured] " << label << ": ticks=" << d.value("ticks", 0) << " missed=" << d.value("missed_ticks", 0)
              << " samples=" << d.value("samples_total", 0) << " tick_ms(median/p95/max)=" << d.value("median_sampling_duration_ms", 0.0) << "/"
              << d.value("p95_sampling_duration_ms", 0.0) << "/" << d.value("max_sampling_duration_ms", 0.0)
              << " open_ms=" << d.value("open_ms", 0.0) << " pdh_read_ms(median/max)=" << d.value("pdh_read_median_ms", 0.0) << "/"
              << d.value("pdh_read_max_ms", 0.0) << " in_ticks_total_ms=" << d.value("total_sampling_duration_ms", 0.0)
              << " sampler_thread_cpu_total=" << d.value("sampler_thread_cpu_seconds", 0.0) << " s ("
              << d.value("sampler_thread_cpu_percent_of_one_core", 0.0) << " % of one core), after open: " << d.value("steady_state_cpu_seconds", 0.0)
              << " s (" << d.value("steady_state_cpu_percent_of_one_core", 0.0) << " % of one core; by cycle counter "
              << (d["steady_state_cpu_percent_by_cycles"].is_null() ? -1.0 : d["steady_state_cpu_percent_by_cycles"].get<double>()) << " %) pdh_expansions=" << d.value("pdh_wildcard_expansions", 0)
              << " statuses=" << d["samples_by_status"].dump() << "\n";
}

// Burns one core on a worker thread until released.
class CpuBurner {
public:
    CpuBurner() : thread_([this] {
        volatile std::uint64_t x = 1;
        while (!stop_) x = x * 6364136223846793005ULL + 1442695040888963407ULL;
    }) {}
    ~CpuBurner() {
        stop_ = true;
        thread_.join();
    }

private:
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

TEST(SensorSamplerRealTest, SamplesThisTestProcessForFiveSecondsAtOneHertz) {
    const auto adapters = findAdapters();
    if (!adapters.rtx) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    ::ludoris::testing::TempDir tmp("sensors");
    UniqueHandle self;
    {
        HANDLE dup = nullptr;
        ASSERT_TRUE(DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &dup, PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0));
        self.reset(dup);
    }
    const auto clock = SessionClock::start();
    SamplerRun run(clock);
    std::vector<char> ballast;   // known memory footprint
    RunOutput out;
    {
        CpuBurner burner;
        ballast.resize(96ull * 1024 * 1024, 1);
        for (std::size_t i = 0; i < ballast.size(); i += 4096) ballast[i] = static_cast<char>(i);
        const auto file = tmp.path() / L"sensor-io.bin";
        out = run.sample(self.get(), GetCurrentProcessId(), adapters.rtx->adapterKey, 5s, 1000, [&] {
            const auto end = std::chrono::steady_clock::now() + 5200ms;
            std::vector<char> block(4 * 1024 * 1024, 7);
            while (std::chrono::steady_clock::now() < end) {
                UniqueHandle f(CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
                DWORD n = 0;
                WriteFile(f.get(), block.data(), static_cast<DWORD>(block.size()), &n, nullptr);
                SetFilePointer(f.get(), 0, nullptr, FILE_BEGIN);
                ReadFile(f.get(), block.data(), static_cast<DWORD>(block.size()), &n, nullptr);
                std::this_thread::sleep_for(250ms);
            }
        });
    }
    printReport("own process, 1 Hz, 5.2 s", out);
    sensortest::expectValueIffOk(out.samples);
    ASSERT_FALSE(out.samples.empty());
    EXPECT_GE(out.report.detail["ticks"].get<int>(), 5);
    EXPECT_EQ(out.report.detail["missed_ticks"], 0);

    // Process CPU: a busy worker thread is about one core.
    const auto cores = byMetric(out.samples, "cpu.process.cores");
    ASSERT_GE(cores.size(), 4u) << statusSummary(cores);
    for (const auto& c : cores) ASSERT_EQ(c.status, MetricStatus::Ok) << c.reason;
    std::cout << "[measured] process cpu cores median=" << medianOk(cores) << " max=" << maxOk(cores) << "\n";
    EXPECT_NEAR(medianOk(cores), 1.0, 0.3);
    const auto pct = byMetric(out.samples, "cpu.process.percent_of_system");
    ASSERT_FALSE(pct.empty());
    EXPECT_NEAR(medianOk(pct) * static_cast<double>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)) / 100.0, medianOk(cores), 0.3);

    // Memory: the 96 MiB ballast is private and resident.
    const auto ws = byMetric(out.samples, "memory.process.working_set_bytes");
    const auto priv = byMetric(out.samples, "memory.process.private_bytes");
    ASSERT_FALSE(ws.empty());
    EXPECT_GT(maxOk(ws), 96.0 * 1024 * 1024);
    EXPECT_GT(maxOk(priv), 96.0 * 1024 * 1024);
    EXPECT_FALSE(byMetric(out.samples, "memory.process.page_faults_per_s").empty());
    EXPECT_EQ(byMetric(out.samples, "memory.process.page_faults_per_s").front().status, MetricStatus::Ok);

    // Process I/O: 4 MiB written and read about every 250 ms.
    const auto wr = byMetric(out.samples, "io.process.write_bytes_per_s");
    const auto rd = byMetric(out.samples, "io.process.read_bytes_per_s");
    ASSERT_GE(wr.size(), 4u);
    EXPECT_EQ(wr.back().status, MetricStatus::Ok) << wr.back().reason;
    EXPECT_GT(maxOk(wr), 4.0 * 1024 * 1024) << "at least one write of 4 MiB per second";
    EXPECT_GT(maxOk(rd), 1.0 * 1024 * 1024);
    EXPECT_NE(wr.back().reason.find("not physical disk"), std::string::npos);

    // System CPU and memory.
    const auto sys = byMetric(out.samples, "cpu.system.percent");
    ASSERT_GE(sys.size(), 4u);
    for (const auto& s : sys) {
        ASSERT_EQ(s.status, MetricStatus::Ok) << s.reason;
        EXPECT_GE(*s.value, 0.0);
        EXPECT_LE(*s.value, 100.0);
    }
    const auto avail = byMetric(out.samples, "memory.system.available_bytes");
    const auto commit = byMetric(out.samples, "memory.system.commit_bytes");
    const auto limit = byMetric(out.samples, "memory.system.commit_limit_bytes");
    ASSERT_FALSE(avail.empty());
    EXPECT_GT(*avail.front().value, 1.0e9);
    EXPECT_GT(*commit.front().value, 1.0e8);
    EXPECT_GE(*limit.front().value, *commit.front().value);

    // Storage: the volume of the test exe maps to one disk, or the sample explains why not.
    const auto mapping = byMetric(out.samples, "disk.mapping");
    const auto diskRead = byPrefix(out.samples, "disk.");
    ASSERT_FALSE(diskRead.empty());
    if (!mapping.empty()) {
        std::cout << "[measured] disk mapping not resolved: " << nlohmann::json(mapping.front().status).dump() << " " << mapping.front().reason << "\n";
        EXPECT_EQ(mapping.front().status, MetricStatus::Ambiguous);
        EXPECT_FALSE(mapping.front().reason.empty());
    } else {
        const std::string id = diskRead.front().metricId.substr(0, diskRead.front().metricId.find('.', 5));
        const auto readBps = byPrefix(out.samples, id + ".read_bytes_per_s");
        const auto queue = byPrefix(out.samples, id + ".queue_length");
        const auto lat = byPrefix(out.samples, id + ".avg_read_latency_ms");
        std::cout << "[measured] disk " << id << " volume=" << diskRead.front().entityId << " read_bytes_per_s: " << statusSummary(readBps)
                  << "max=" << maxOk(readBps) << "; queue: " << statusSummary(queue) << "; latency: " << statusSummary(lat) << " max=" << maxOk(lat) << " ms\n";
        EXPECT_GE(readBps.size(), 4u);
        EXPECT_EQ(readBps.back().status, MetricStatus::Ok) << readBps.back().reason;
        EXPECT_EQ(queue.back().status, MetricStatus::Ok) << queue.back().reason;
        EXPECT_GT(maxOk(readBps), 0.0);
        for (const auto& l : lat)
            if (l.status != MetricStatus::Ok) EXPECT_FALSE(l.reason.empty());
    }

    // NVML on the selected RTX: report every channel, assert the ones every GeForce provides.
    const std::string key = sensor_metrics::keyToken(adapters.rtx->adapterKey);
    std::map<std::string, std::string> nvmlStatus;
    for (const auto& s : byPrefix(out.samples, "gpu." + key + ".")) {
        nvmlStatus[s.metricId] = nlohmann::json(s.status).get<std::string>() + (s.value ? " " + std::to_string(*s.value) : "");
    }
    for (const auto& [id, st] : nvmlStatus) std::cout << "[measured] nvml " << id << " -> " << st << "\n";
    for (const char* name : {"utilization_percent", "memory_used_bytes", "temperature_c", "clock_graphics_mhz", "clock_memory_mhz", "power_w"}) {
        const auto v = byMetric(out.samples, "gpu." + key + "." + name);
        ASSERT_GE(v.size(), 5u) << name;
        EXPECT_EQ(v.back().status, MetricStatus::Ok) << name << ": " << v.back().reason;
    }
    EXPECT_GT(*byMetric(out.samples, "gpu." + key + ".memory_used_bytes").back().value, 1.0e8);
    EXPECT_GT(*byMetric(out.samples, "gpu." + key + ".temperature_c").back().value, 10.0);
    EXPECT_LT(*byMetric(out.samples, "gpu." + key + ".temperature_c").back().value, 110.0);
    EXPECT_TRUE(byMetric(out.samples, "gpu." + key + ".pcie_tx_kb_per_s").empty()) << "PCIe throughput is off by default";

    // PDH GPU counters for a process that draws nothing: explicit, explained, no value without ok.
    const auto engine = byPrefix(out.samples, "gpu.process.engine");
    ASSERT_FALSE(engine.empty());
    std::cout << "[measured] own process GPU engine samples: " << statusSummary(engine) << " first: " << engine.front().metricId << " / "
              << engine.front().reason << "\n";
    for (const auto& e : engine)
        if (e.status != MetricStatus::Ok) EXPECT_FALSE(e.reason.empty());
    ASSERT_FALSE(byPrefix(out.samples, "gpu.process.memory_dedicated_bytes").empty());

    // Adapter memory is a labelled device aggregate.
    const auto aggregate = byPrefix(out.samples, "gpu.adapter.");
    ASSERT_FALSE(aggregate.empty());
    EXPECT_EQ(aggregate.back().status, MetricStatus::Ok) << aggregate.back().reason;
    EXPECT_NE(aggregate.back().reason.find("device aggregate"), std::string::npos);

    // Attribution: this process uses no GPU engine, so the decision is "ambiguous" with an explanation.
    ASSERT_FALSE(out.attributions.empty());
    std::cout << "[measured] own process attribution: " << out.attributions.back().first << " (" << out.attributions.back().second["reason"].get<std::string>() << ")\n";
    EXPECT_TRUE(out.attributions.back().second["final"].get<bool>());

    // The sampler's own cost is asserted over a longer run in SteadyStateOverheadStaysBelowHalfAPercentOfOneCore.
    EXPECT_LT(out.report.detail["max_sampling_duration_ms"].get<double>(), 250.0);
}

TEST(SensorSamplerRealTest, SteadyStateOverheadStaysBelowHalfAPercentOfOneCore) {
#if defined(__SANITIZE_ADDRESS__)
    // The budget is a claim about the shipped build. AddressSanitizer instruments every memory access and inflates the
    // sampler's CPU time (0.62 % measured here against 0.5 %), so the number says nothing about the product. Debug and
    // Release builds still enforce it.
    GTEST_SKIP() << "CPU-overhead budget is not meaningful in an AddressSanitizer build";
#endif
    const auto adapters = findAdapters();
    if (!adapters.rtx) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    HANDLE dup = nullptr;
    ASSERT_TRUE(DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &dup, PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0));
    UniqueHandle self(dup);
    const auto clock = SessionClock::start();
    SamplerRun run(clock);
    const auto out = run.sample(self.get(), GetCurrentProcessId(), adapters.rtx->adapterKey, 26s, 1000);
    printReport("own process, 1 Hz, 26 s (overhead)", out);
    sensortest::expectValueIffOk(out.samples);
    for (const auto& s : out.samples)
        if (s.status == MetricStatus::Lost || s.status == MetricStatus::Invalid) std::cout << "[measured] " << nlohmann::json(s.status).dump() << " " << s.metricId << ": " << s.reason << "\n";
    EXPECT_GE(out.report.detail["ticks"].get<int>(), 25);
    EXPECT_EQ(out.report.detail["missed_ticks"], 0);
    // The one-time open() (adapter lookup, volume mapping, PDH setup) is excluded; it is reported as open_ms.
    // The budget is checked against the cycle counter. GetThreadTimes charges whole 15.6 ms clock ticks to whatever is
    // running when the clock fires, so for a thread that works about 5 ms a second it swung from 0.12 to 1.59 % between
    // runs of the same work, at times claiming more CPU than the thread had spent inside its ticks at all. It is still
    // printed above and kept in the report.
    ASSERT_FALSE(out.report.detail["steady_state_cpu_percent_by_cycles"].is_null());
    EXPECT_GT(out.report.detail["steady_state_cpu_percent_by_cycles"].get<double>(), 0.0);
    EXPECT_LT(out.report.detail["steady_state_cpu_percent_by_cycles"].get<double>(), 0.5);
    EXPECT_LT(out.report.detail["max_sampling_duration_ms"].get<double>(), 100.0);
}

TEST(SensorSamplerRealTest, PcieThroughputIsOptInAndReadAtMostOncePerConfiguredInterval) {
    const auto adapters = findAdapters();
    if (!adapters.rtx) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    HANDLE dup = nullptr;
    ASSERT_TRUE(DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &dup, PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0));
    UniqueHandle self(dup);
    const auto clock = SessionClock::start();
    CollectingSink sink;
    SensorSamplerOptions options;
    options.pcieThroughputEveryS = 10;
    SensorSampler sampler(makeSystemSensorSources(hardware()), options);
    ProviderContext ctx;
    ctx.process.pid = GetCurrentProcessId();
    ctx.processHandle = self.get();
    ctx.clock = &clock;
    ctx.sink = &sink;
    ctx.adapterKey = adapters.rtx->adapterKey;
    ctx.sampleIntervalMs = 500;
    ASSERT_TRUE(sampler.start(ctx).ok());
    std::this_thread::sleep_for(3200ms);
    const auto report = sampler.stop();
    const std::string key = sensor_metrics::keyToken(adapters.rtx->adapterKey);
    const auto tx = byMetric(sink.samples(), "gpu." + key + ".pcie_tx_kb_per_s");
    const auto rx = byMetric(sink.samples(), "gpu." + key + ".pcie_rx_kb_per_s");
    ASSERT_EQ(tx.size(), 1u) << "read on the first tick only, the next read is 10 s later";
    ASSERT_EQ(rx.size(), 1u);
    std::cout << "[measured] pcie throughput tx: " << nlohmann::json(tx[0].status).dump() << " " << (tx[0].value ? std::to_string(*tx[0].value) : tx[0].reason)
              << "; rx: " << nlohmann::json(rx[0].status).dump() << " " << (rx[0].value ? std::to_string(*rx[0].value) : rx[0].reason)
              << "; slowest tick " << report.detail["max_sampling_duration_ms"] << " ms\n";
    sensortest::expectValueIffOk(sink.samples());
    EXPECT_EQ(report.detail["missed_ticks"], 0);
}

TEST(SensorSamplerRealTest, ProcessExitTurnsProcessReadingsIntoLostSamples) {
    const auto adapters = findAdapters();
    if (!adapters.rtx) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    // The helper is a copy of this test executable that only sleeps (see tests\support\test_main.cpp).
    wchar_t exe[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\" --ludoris-helper-sleep-ms 1600";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    ASSERT_TRUE(CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
    UniqueHandle thread(pi.hThread);
    UniqueHandle proc(pi.hProcess);
    const auto clock = SessionClock::start();
    SamplerRun run(clock);
    const auto out = run.sample(proc.get(), pi.dwProcessId, adapters.rtx->adapterKey, 3500ms, 250);
    WaitForSingleObject(proc.get(), 5000);
    sensortest::expectValueIffOk(out.samples);
    const auto ws = byMetric(out.samples, "memory.process.working_set_bytes");
    ASSERT_GE(ws.size(), 8u);
    EXPECT_EQ(ws.front().status, MetricStatus::Ok) << ws.front().reason;
    EXPECT_EQ(ws.back().status, MetricStatus::Lost);
    EXPECT_NE(ws.back().reason.find("exited"), std::string::npos);
    EXPECT_FALSE(ws.back().value.has_value());
    // The system-wide readings keep flowing.
    EXPECT_EQ(byMetric(out.samples, "memory.system.available_bytes").back().status, MetricStatus::Ok);
    std::cout << "[measured] helper exit: process memory statuses " << statusSummary(ws) << "\n";
}

// ---- the self-owned renderer ------------------------------------------------------------------------------------------------

struct RendererRun {
    RunOutput out;
    nlohmann::json startup;
    double launchToFirstEngineOkS = -1;
    double launchToFirstEngineSampleS = -1;
    bool started = false;
};

RendererRun runRenderer(const std::string& vendor, const std::string& selectedAdapterKey, const std::filesystem::path& truthCsv) {
    RendererRun r;
    const auto clock = SessionClock::start();
    ::ludoris::testing::RendererProcess rend;
    std::string err;
    if (!rend.start({"--duration-s", "12", "--cap-fps", "60", "--gpu-load", "40000", "--adapter-vendor", vendor, "--ground-truth", pathToUtf8(truthCsv)}, &err)) {
        ADD_FAILURE() << "renderer did not start: " << err;
        return r;
    }
    const auto startup = rend.waitStartupJson();
    if (!startup) {
        ADD_FAILURE() << "renderer printed no startup line; stderr: " << rend.stderrText();
        return r;
    }
    r.startup = *startup;
    r.started = true;
    const auto launch = clock.toElapsed(rend.launchQpc());
    UniqueHandle h = openLimited(rend.pid());
    if (!h) {
        ADD_FAILURE() << "OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION) failed for the renderer";
        return r;
    }
    SamplerRun run(clock);
    r.out = run.sample(h.get(), rend.pid(), selectedAdapterKey, 9s, 1000);
    const auto exit = rend.waitExit(15s);
    EXPECT_TRUE(exit.has_value()) << "the renderer must exit by itself; the job object kills it otherwise";
    rend.kill();
    if (launch.ok()) {
        for (const auto& s : r.out.samples) {
            if (!s.metricId.starts_with("gpu.process.engine.")) continue;
            const double t = static_cast<double>(s.intervalEnd.value - launch.value().value) / 1e9;
            if (r.launchToFirstEngineSampleS < 0) r.launchToFirstEngineSampleS = t;
            if (s.status == MetricStatus::Ok && r.launchToFirstEngineOkS < 0) r.launchToFirstEngineOkS = t;
        }
    }
    return r;
}

TEST(SensorSamplerRealTest, RendererOnTheRtx5090IsAttributedAndShowsEngineActivity) {
    const auto adapters = findAdapters();
    if (!adapters.rtx) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    ::ludoris::testing::TempDir tmp("sensors-r");
    const auto r = runRenderer("nvidia", adapters.rtx->adapterKey, tmp.path() / L"truth.csv");
    ASSERT_TRUE(r.started);
    const auto& out = r.out;
    printReport("renderer on the NVIDIA adapter", out);
    sensortest::expectValueIffOk(out.samples);

    const std::string rtxLuid = adapters.rtx->luid;
    EXPECT_EQ(canonicalLuid(r.startup["adapter"]["luid"].get<std::string>()).value_or(""), rtxLuid) << "the renderer drew on the selected adapter";

    const auto engine3d = byMetric(out.samples, "gpu.process.engine." + rtxLuid + ".3d.percent");
    std::cout << "[measured] renderer 3D engine on RTX: " << statusSummary(engine3d) << "max=" << maxOk(engine3d) << " median=" << medianOk(engine3d)
              << "; first engine sample " << r.launchToFirstEngineSampleS << " s and first ok value " << r.launchToFirstEngineOkS
              << " s after launch\n";
    ASSERT_FALSE(engine3d.empty());
    EXPECT_GT(maxOk(engine3d), 0.0) << "nonzero 3D utilization for the renderer's pid on the 5090 LUID";

    // Attribution.
    ASSERT_FALSE(out.attributions.empty());
    for (const auto& [s, e] : out.attributions) std::cout << "[measured] attribution update: " << s << " final=" << e["final"] << " ticks=" << e["ticks_observed"] << "\n";
    EXPECT_EQ(out.attributions.front().first, "verified");
    EXPECT_FALSE(out.attributions.front().second["final"].get<bool>()) << "decided before the stop";
    EXPECT_EQ(out.attributions.back().first, "verified");
    EXPECT_EQ(out.report.detail["attribution"]["status"], "verified");
    std::cout << "[measured] attribution evidence: " << out.attributions.back().second.dump() << "\n";

    // Board-level NVML under the 40000-iteration load and the renderer's own CPU/memory.
    const std::string key = sensor_metrics::keyToken(adapters.rtx->adapterKey);
    const auto util = byMetric(out.samples, "gpu." + key + ".utilization_percent");
    std::cout << "[measured] NVML utilization median=" << medianOk(util) << " max=" << maxOk(util) << "; power max=" << maxOk(byMetric(out.samples, "gpu." + key + ".power_w"))
              << " W; graphics clock max=" << maxOk(byMetric(out.samples, "gpu." + key + ".clock_graphics_mhz")) << " MHz\n";
    EXPECT_GT(maxOk(util), 0.0);
    const auto procMem = byPrefix(out.samples, "gpu.process.memory_dedicated_bytes." + rtxLuid);
    std::cout << "[measured] renderer GPU dedicated memory: " << statusSummary(procMem) << "max=" << maxOk(procMem) << " bytes\n";
    EXPECT_GT(maxOk(procMem), 0.0);
    const auto cpu = byMetric(out.samples, "cpu.process.cores");
    ASSERT_FALSE(cpu.empty());
    EXPECT_EQ(cpu.back().status, MetricStatus::Ok);
    const auto adapterMem = byMetric(out.samples, "gpu.adapter." + rtxLuid + ".memory_dedicated_bytes");
    ASSERT_FALSE(adapterMem.empty());
    EXPECT_EQ(adapterMem.back().status, MetricStatus::Ok);
}

TEST(SensorSamplerRealTest, RendererOnTheIntegratedGpuIsNotNvidiaAndLeavesTheRtxIdle) {
    const auto adapters = findAdapters();
    if (!adapters.rtx || !adapters.igpu) GTEST_SKIP() << "needs an NVIDIA adapter and an AMD adapter";
    ::ludoris::testing::TempDir tmp("sensors-a");
    const auto r = runRenderer("amd", adapters.rtx->adapterKey, tmp.path() / L"truth.csv");
    ASSERT_TRUE(r.started);
    const auto& out = r.out;
    printReport("renderer on the AMD adapter, RTX selected", out);
    sensortest::expectValueIffOk(out.samples);
    const std::string igpuLuid = adapters.igpu->luid;
    EXPECT_EQ(canonicalLuid(r.startup["adapter"]["luid"].get<std::string>()).value_or(""), igpuLuid);

    ASSERT_FALSE(out.attributions.empty());
    for (const auto& [s, e] : out.attributions) std::cout << "[measured] attribution update: " << s << " final=" << e["final"] << "\n";
    EXPECT_EQ(out.attributions.back().first, "not_nvidia");
    EXPECT_EQ(out.report.detail["attribution"]["status"], "not_nvidia");
    std::cout << "[measured] attribution evidence: " << out.attributions.back().second.dump() << "\n";

    // No real 3D or compute activity on the 5090 LUID, activity on the iGPU.
    double rtx3dMax = 0;
    for (const auto& s : out.samples) {
        if (!s.metricId.starts_with("gpu.process.engine." + adapters.rtx->luid + ".")) continue;
        const bool renders = s.metricId.find(".3d.") != std::string::npos || s.metricId.find(".compute") != std::string::npos;
        if (renders && s.status == MetricStatus::Ok) {
            rtx3dMax = std::max(rtx3dMax, *s.value);
            EXPECT_LT(*s.value, AttributionOptions{}.activeThresholdPercent) << s.metricId << " must stay below the attribution noise floor";
        }
    }
    std::cout << "[measured] iGPU run: largest 3D/compute reading on the RTX LUID = " << rtx3dMax << " %\n";
    const auto igpu3d = byMetric(out.samples, "gpu.process.engine." + igpuLuid + ".3d.percent");
    std::cout << "[measured] renderer 3D engine on the iGPU: " << statusSummary(igpu3d) << "max=" << maxOk(igpu3d) << "\n";
    EXPECT_GT(maxOk(igpu3d), 0.0);
    // The selected 5090 sits idle from this process's point of view: its board level reading is labelled selected-GPU only.
    const auto util = byMetric(out.samples, "gpu." + sensor_metrics::keyToken(adapters.rtx->adapterKey) + ".utilization_percent");
    ASSERT_FALSE(util.empty());
    EXPECT_NE(util.back().reason.find("selected GPU only"), std::string::npos);
}

}  // namespace
}  // namespace ludoris::capture
