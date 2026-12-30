#include "capture/sensors/sensor_engine.h"

#include "scripted_sources.h"

#include <gtest/gtest.h>

namespace ludoris::capture {
namespace {

using namespace sensortest;
namespace sm = sensor_metrics;

constexpr std::uint64_t kRtx = 0x156A2, kIgpu = 0x1896A;
constexpr const char* kKey = "pci:0000:01:00.0";
constexpr std::uint32_t kPid = 4242;

struct Fixture {
    ScriptedSources src;
    std::vector<SensorSample> out;
    std::vector<std::pair<std::string, nlohmann::json>> attributions;
    SensorEngineConfig cfg;
    std::unique_ptr<SensorTickEngine> engine;
    int tickNo = 0;

    explicit Fixture(bool withDisk = true, bool withGpu = true) {
        src.info.adapters = {nvidiaCard(kKey, kRtx), amdIgpu("pci:0000:6c:00.0", kIgpu)};
        if (withGpu) src.info.selected = Measured<AdapterIdentity>::ok(src.info.adapters[0]);
        else src.info.selected = Measured<AdapterIdentity>::missing(MetricStatus::Unsupported, "scripted: no adapter");
        if (withDisk) {
            src.info.diskNumber = Measured<int>::ok(1);
            src.info.volume = "C:";
        } else {
            src.info.diskNumber = Measured<int>::missing(MetricStatus::Ambiguous, "the volume spans two disks");
            src.info.volume = "D:";
        }
        cfg.pid = kPid;
        cfg.adapterKey = kKey;
        const auto none = Measured<double>::missing(MetricStatus::NotCollected, "scripted: no reading");
        src.pdh.disk = DiskPdhReading{none, none, none, none};
        src.pdh.gpuEngine.status = MetricStatus::Ok;
        src.pdh.gpuProcessDedicated.status = MetricStatus::Ok;
        src.pdh.gpuProcessShared.status = MetricStatus::Ok;
        src.pdh.gpuAdapterDedicated.status = MetricStatus::Ok;
        src.pdh.gpuAdapterShared.status = MetricStatus::Ok;
    }
    void start() {
        engine = std::make_unique<SensorTickEngine>(
            src, cfg, [this](SensorSample&& s) { out.push_back(std::move(s)); },
            [this](const std::string& st, const nlohmann::json& ev) { attributions.emplace_back(st, ev); });
        engine->begin(src.open(SensorTarget{kPid, nullptr, kKey}));
    }
    // Runs one tick at `atSeconds` and returns the samples it produced.
    std::vector<SensorSample> tick(double atSeconds) {
        const std::size_t before = out.size();
        engine->tick(ElapsedNs{static_cast<std::int64_t>(atSeconds * 1e9)});
        ++tickNo;
        return std::vector<SensorSample>(out.begin() + static_cast<std::ptrdiff_t>(before), out.end());
    }
};

const SensorSample* find(const std::vector<SensorSample>& v, const std::string& id) {
    for (const auto& s : v)
        if (s.metricId == id) return &s;
    return nullptr;
}

TEST(SensorEngineTest, FirstTickPrimesDeltaMetricsAndEmitsGauges) {
    Fixture f;
    f.start();
    const auto t0 = f.tick(0.0);
    EXPECT_EQ(find(t0, "cpu.process.cores"), nullptr);
    EXPECT_EQ(find(t0, "cpu.system.percent"), nullptr);
    EXPECT_EQ(find(t0, "io.process.read_bytes_per_s"), nullptr);
    EXPECT_EQ(find(t0, "memory.process.page_faults_per_s"), nullptr);
    const auto* ws = find(t0, "memory.process.working_set_bytes");
    ASSERT_NE(ws, nullptr);
    EXPECT_EQ(ws->status, MetricStatus::Ok);
    EXPECT_EQ(ws->intervalStart.value, 0);
    EXPECT_EQ(ws->intervalEnd.value, 0);
    EXPECT_NE(find(t0, "memory.system.available_bytes"), nullptr);
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, ProcessorPowerIsRecordedOnlyWhereWindowsMeasuresIt) {
    Fixture f;
    f.start();
    EXPECT_EQ(find(f.tick(0.0), "cpu.package_power_w"), nullptr) << "no counter on this PC: nothing is recorded";
    f.src.pdh.cpuPackagePowerWatts = Measured<double>::ok(101.5);
    const auto samples = f.tick(1.0);
    const auto* power = find(samples, "cpu.package_power_w");
    ASSERT_NE(power, nullptr);
    EXPECT_EQ(power->status, MetricStatus::Ok);
    EXPECT_DOUBLE_EQ(*power->value, 101.5);
    EXPECT_EQ(power->unit, "watts");
}

TEST(SensorEngineTest, ProcessCpuIsReportedAsCoresAndPercentOfLogicalCapacity) {
    Fixture f;
    f.src.logical = 8;
    f.start();
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({0, 0});
    f.tick(0.0);
    // 2.0 s of CPU time (kernel 0.5 + user 1.5) over a 1 s interval = 2 core equivalents = 25 % of 8 logical processors.
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({5'000'000, 15'000'000});
    const auto t1 = f.tick(1.0);
    const auto* cores = find(t1, "cpu.process.cores");
    const auto* pct = find(t1, "cpu.process.percent_of_system");
    ASSERT_TRUE(cores && pct);
    EXPECT_EQ(cores->status, MetricStatus::Ok);
    EXPECT_NEAR(*cores->value, 2.0, 1e-9);
    EXPECT_NEAR(*pct->value, 25.0, 1e-9);
    EXPECT_EQ(cores->unit, "core_equivalents");
    EXPECT_EQ(cores->scope, MetricScope::Process);
    EXPECT_EQ(cores->entityId, "4242");
    EXPECT_EQ(cores->intervalStart.value, 0);
    EXPECT_EQ(cores->intervalEnd.value, 1'000'000'000);
    // The next interval is 0.5 s long with 1 s of CPU time: 2 core equivalents.
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({10'000'000, 20'000'000});
    const auto t2 = f.tick(1.5);
    EXPECT_NEAR(*find(t2, "cpu.process.cores")->value, 2.0, 1e-9);
    EXPECT_EQ(find(t2, "cpu.process.cores")->intervalStart.value, 1'000'000'000);
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, SystemCpuUsesIdleAndKernelDeltas) {
    Fixture f;
    f.start();
    f.src.sysCpu = Measured<SystemCpuTimes>::ok({1000, 2000, 1000});   // kernel time includes idle
    f.tick(0.0);
    f.src.sysCpu = Measured<SystemCpuTimes>::ok({1000 + 600, 2000 + 800, 1000 + 200});   // total 1000, idle 600 -> 40 % busy
    const auto t1 = f.tick(1.0);
    EXPECT_NEAR(*find(t1, "cpu.system.percent")->value, 40.0, 1e-9);
}

TEST(SensorEngineTest, ProcessMemoryAndPageFaultRate) {
    Fixture f;
    f.start();
    f.src.procMem = Measured<ProcessMemoryCounters>::ok({100, 80, 1000});
    f.tick(0.0);
    f.src.procMem = Measured<ProcessMemoryCounters>::ok({200 * 1024 * 1024ULL, 150 * 1024 * 1024ULL, 1500});
    const auto t1 = f.tick(2.0);
    EXPECT_EQ(*find(t1, "memory.process.working_set_bytes")->value, 200.0 * 1024 * 1024);
    EXPECT_EQ(*find(t1, "memory.process.private_bytes")->value, 150.0 * 1024 * 1024);
    EXPECT_NEAR(*find(t1, "memory.process.page_faults_per_s")->value, 250.0, 1e-9);   // 500 faults over 2 s
}

TEST(SensorEngineTest, SystemMemoryGauges) {
    Fixture f;
    f.start();
    f.src.sysMem = Measured<SystemMemoryCounters>::ok({1000, 2000, 3000});
    const auto t0 = f.tick(0.0);
    EXPECT_EQ(*find(t0, "memory.system.available_bytes")->value, 1000.0);
    EXPECT_EQ(*find(t0, "memory.system.commit_bytes")->value, 2000.0);
    EXPECT_EQ(*find(t0, "memory.system.commit_limit_bytes")->value, 3000.0);
}

TEST(SensorEngineTest, ProcessIoIsLabelledAsNotPhysicalDisk) {
    Fixture f;
    f.start();
    f.src.procIo = Measured<ProcessIoTotals>::ok({1000, 5000});
    f.tick(0.0);
    f.src.procIo = Measured<ProcessIoTotals>::ok({1000 + 4096, 5000 + 8192});
    const auto t1 = f.tick(1.0);
    const auto* rd = find(t1, "io.process.read_bytes_per_s");
    const auto* wr = find(t1, "io.process.write_bytes_per_s");
    ASSERT_TRUE(rd && wr);
    EXPECT_NEAR(*rd->value, 4096.0, 1e-9);
    EXPECT_NEAR(*wr->value, 8192.0, 1e-9);
    EXPECT_NE(rd->reason.find("process I/O, not physical disk"), std::string::npos);
    EXPECT_EQ(rd->unit, "bytes_per_s");
}

TEST(SensorEngineTest, CounterGoingBackwardsIsInvalidThenReprimes) {
    Fixture f;
    f.start();
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({100, 100});
    f.src.procIo = Measured<ProcessIoTotals>::ok({100, 100});
    f.src.procMem = Measured<ProcessMemoryCounters>::ok({1, 1, 1000});
    f.tick(0.0);
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({50, 100});   // went backwards (restart or wraparound)
    f.src.procIo = Measured<ProcessIoTotals>::ok({10, 100});
    f.src.procMem = Measured<ProcessMemoryCounters>::ok({1, 1, 10});
    const auto t1 = f.tick(1.0);
    for (const char* id : {"cpu.process.cores", "cpu.process.percent_of_system", "io.process.read_bytes_per_s", "io.process.write_bytes_per_s",
                           "memory.process.page_faults_per_s"}) {
        const auto* s = find(t1, id);
        ASSERT_NE(s, nullptr) << id;
        EXPECT_EQ(s->status, MetricStatus::Invalid) << id;
        EXPECT_FALSE(s->value.has_value()) << id;
        EXPECT_NE(s->reason.find("backwards"), std::string::npos) << id;
    }
    // The next tick compares against the new baseline and recovers.
    f.src.procCpu = Measured<ProcessCpuTimes>::ok({50 + 5'000'000, 100});
    const auto t2 = f.tick(2.0);
    EXPECT_EQ(find(t2, "cpu.process.cores")->status, MetricStatus::Ok);
    EXPECT_NEAR(*find(t2, "cpu.process.cores")->value, 0.5, 1e-9);
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, DeniedIoIsReportedOnceAndNotQueriedAgain) {
    Fixture f;
    f.start();
    f.src.procIo = Measured<ProcessIoTotals>::missing(MetricStatus::Denied, "GetProcessIoCounters failed with Windows error 5 (the process is protected)");
    for (int i = 0; i < 4; ++i) {
        const auto t = f.tick(i * 1.0);
        for (const char* id : {"io.process.read_bytes_per_s", "io.process.write_bytes_per_s"}) {
            const auto* s = find(t, id);
            ASSERT_NE(s, nullptr);
            EXPECT_EQ(s->status, MetricStatus::Denied);
            EXPECT_FALSE(s->value.has_value());
            EXPECT_NE(s->reason.find("Windows error 5"), std::string::npos);
            EXPECT_NE(s->reason.find("not physical disk"), std::string::npos);
        }
    }
    EXPECT_EQ(f.src.procIoCalls, 1) << "a denial is latched, the protected process is not hammered every second";
    EXPECT_EQ(f.src.procCpuCalls, 4) << "other sources keep being read";
}

TEST(SensorEngineTest, TransientFailureIsRetriedAndLostProcessIsReported) {
    Fixture f;
    f.start();
    f.src.procMem = Measured<ProcessMemoryCounters>::missing(MetricStatus::Lost, "the process has exited");
    const auto t0 = f.tick(0.0);
    EXPECT_EQ(find(t0, "memory.process.working_set_bytes")->status, MetricStatus::Lost);
    f.src.procMem = Measured<ProcessMemoryCounters>::missing(MetricStatus::Invalid, "temporary");
    f.tick(1.0);
    EXPECT_EQ(f.src.procMemCalls, 2);
}

TEST(SensorEngineTest, NvmlChannelsAreMappedAndUnsupportedOnesCarryNoValue) {
    Fixture f;
    f.start();
    inventory::NvmlSample s;
    using M = inventory::GpuMetric;
    for (auto& v : s.values) v = Measured<double>::missing(MetricStatus::NotCollected, "scripted");
    s.at(M::UtilPercent) = okD(37);
    s.at(M::MemUsedBytes) = okD(4.0e9);
    s.at(M::TemperatureC) = okD(61);
    s.at(M::ClockGraphicsMhz) = okD(2400);
    s.at(M::ClockMemoryMhz) = okD(14000);
    s.at(M::ClockSmMhz) = Measured<double>::missing(MetricStatus::Unsupported, "nvmlDeviceGetClockInfo(sm) is not supported on this device");
    s.at(M::PowerMw) = okD(215500);
    s.at(M::ClockEventReasons) = okD(4);
    s.at(M::PcieGenerationCurrent) = okD(5);
    s.at(M::PcieWidthCurrent) = okD(16);
    f.src.gpu = Measured<inventory::NvmlSample>::ok(s);
    const auto t0 = f.tick(0.0);
    EXPECT_NEAR(*find(t0, "gpu.pci_0000_01_00_0.utilization_percent")->value, 37, 1e-9);
    EXPECT_NEAR(*find(t0, "gpu.pci_0000_01_00_0.power_w")->value, 215.5, 1e-9) << "NVML reports mW, the sample is in watts";
    EXPECT_EQ(find(t0, "gpu.pci_0000_01_00_0.power_w")->unit, "watts");
    EXPECT_EQ(*find(t0, "gpu.pci_0000_01_00_0.pcie_gen")->value, 5.0);
    EXPECT_EQ(*find(t0, "gpu.pci_0000_01_00_0.pcie_width")->value, 16.0);
    const auto* sm = find(t0, "gpu.pci_0000_01_00_0.clock_sm_mhz");
    ASSERT_NE(sm, nullptr);
    EXPECT_EQ(sm->status, MetricStatus::Unsupported);
    EXPECT_FALSE(sm->value.has_value());
    EXPECT_EQ(sm->entityId, kKey);
    EXPECT_NE(sm->reason.find("not supported"), std::string::npos);
    EXPECT_EQ(find(t0, "gpu.pci_0000_01_00_0.pcie_tx_kb_per_s"), nullptr) << "PCIe throughput is not read unless asked for";
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, PcieThroughputIsReadAtMostEveryConfiguredInterval) {
    Fixture f;
    f.cfg.pcieThroughputEveryNs = 10 * kSec;
    f.start();
    f.src.gpu = Measured<inventory::NvmlSample>::ok(inventory::NvmlSample{});
    for (int i = 0; i <= 21; ++i) f.tick(i * 1.0);
    ASSERT_EQ(f.src.pcieRequests.size(), 22u);
    int requested = 0;
    for (std::size_t i = 0; i < f.src.pcieRequests.size(); ++i) {
        if (f.src.pcieRequests[i]) {
            ++requested;
            EXPECT_TRUE(i == 0 || i == 10 || i == 20) << "tick " << i;
        }
    }
    EXPECT_EQ(requested, 3);
    Fixture off;
    off.start();
    off.src.gpu = Measured<inventory::NvmlSample>::ok(inventory::NvmlSample{});
    for (int i = 0; i < 15; ++i) off.tick(i * 1.0);
    for (bool r : off.src.pcieRequests) EXPECT_FALSE(r);
}

TEST(SensorEngineTest, UnavailableGpuDeviceIsOneExplicitSamplePerTick) {
    Fixture f;   // the scripted NVML says Unsupported
    f.start();
    const auto t0 = f.tick(0.0);
    const auto* d = find(t0, "gpu.pci_0000_01_00_0.device");
    ASSERT_NE(d, nullptr);
    EXPECT_EQ(d->status, MetricStatus::Unsupported);
    EXPECT_FALSE(d->value.has_value());
    EXPECT_EQ(find(t0, "gpu.pci_0000_01_00_0.utilization_percent"), nullptr);
    Fixture noAdapter(true, false);
    noAdapter.start();
    const auto n0 = noAdapter.tick(0.0);
    const auto* nd = find(n0, "gpu.pci_0000_01_00_0.device");
    ASSERT_NE(nd, nullptr);
    EXPECT_EQ(noAdapter.src.gpuCalls, 0) << "no NVML call for an adapter that cannot be resolved";
    EXPECT_EQ(nd->reason, "scripted: no adapter");
}

TEST(SensorEngineTest, AmbiguousDiskMappingIsOneAmbiguousSamplePerTick) {
    Fixture f(false);
    f.start();
    for (int i = 0; i < 3; ++i) {
        const auto t = f.tick(i * 1.0);
        const auto* s = find(t, "disk.mapping");
        ASSERT_NE(s, nullptr);
        EXPECT_EQ(s->status, MetricStatus::Ambiguous);
        EXPECT_FALSE(s->value.has_value());
        EXPECT_EQ(s->entityId, "D:");
        EXPECT_NE(s->reason.find("two disks"), std::string::npos);
    }
}

TEST(SensorEngineTest, DiskMetricsUseTheMappedDiskAndConvertLatencyToMilliseconds) {
    Fixture f;
    f.start();
    f.src.pdh.disk.readBytesPerSecond = okD(250e6);
    f.src.pdh.disk.readsPerSecond = okD(1200);
    f.src.pdh.disk.avgReadSeconds = okD(0.00045);
    f.src.pdh.disk.queueLength = okD(2);
    const auto t = f.tick(0.0);
    EXPECT_EQ(*find(t, "disk.1.read_bytes_per_s")->value, 250e6);
    EXPECT_NEAR(*find(t, "disk.1.avg_read_latency_ms")->value, 0.45, 1e-9);
    EXPECT_EQ(*find(t, "disk.1.queue_length")->value, 2.0);
    EXPECT_EQ(find(t, "disk.1.read_bytes_per_s")->entityId, "C:");
}

TEST(SensorEngineTest, LatencyWithNoReadsIsNotCollectedNeverZero) {
    Fixture f;
    f.start();
    f.src.pdh.disk.readBytesPerSecond = okD(0);
    f.src.pdh.disk.readsPerSecond = okD(0);
    f.src.pdh.disk.avgReadSeconds = okD(0);
    f.src.pdh.disk.queueLength = okD(0);
    const auto t = f.tick(0.0);
    const auto* lat = find(t, "disk.1.avg_read_latency_ms");
    ASSERT_NE(lat, nullptr);
    EXPECT_EQ(lat->status, MetricStatus::NotCollected);
    EXPECT_FALSE(lat->value.has_value());
    EXPECT_EQ(find(t, "disk.1.read_bytes_per_s")->status, MetricStatus::Ok) << "zero throughput is a real measurement";
}

TEST(SensorEngineTest, PrimingPdhCounterIsNotCollected) {
    Fixture f;
    f.start();
    const auto bad = Measured<double>::missing(MetricStatus::NotCollected, "priming: the counter needs two collections to produce a rate");
    f.src.pdh.disk = DiskPdhReading{bad, bad, bad, bad};
    const auto t = f.tick(0.0);
    EXPECT_EQ(find(t, "disk.1.read_bytes_per_s")->status, MetricStatus::NotCollected);
    EXPECT_EQ(find(t, "disk.1.queue_length")->status, MetricStatus::NotCollected);
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, GpuEnginesAreSummedPerAdapterAndEngineType) {
    Fixture f;
    f.start();
    f.src.pdh.gpuEngine.items = {
        {engineInstance(kPid, kRtx, 0, "3D"), okD(41.5)},
        {engineInstance(kPid, kRtx, 1, "3D"), okD(8.5)},
        {engineInstance(kPid, kRtx, 12, "Copy"), okD(1.25)},
        {engineInstance(kPid, kRtx, 13, "Copy"), okD(0.75)},
        {engineInstance(kPid, kIgpu, 0, "3D"), okD(0)},
        {engineInstance(kPid + 1, kRtx, 0, "3D"), okD(99)},   // another process: ignored
        {"pid_garbage", okD(5)},                              // unparsable: ignored
    };
    const auto t = f.tick(0.0);
    const std::string rtx = formatCanonicalLuid(kRtx);
    const auto* d3 = find(t, "gpu.process.engine." + rtx + ".3d.percent");
    ASSERT_NE(d3, nullptr);
    EXPECT_NEAR(*d3->value, 50.0, 1e-9);
    EXPECT_EQ(d3->scope, MetricScope::Process);
    EXPECT_NEAR(*find(t, "gpu.process.engine." + rtx + ".copy.percent")->value, 2.0, 1e-9);
    const auto* ig = find(t, "gpu.process.engine." + formatCanonicalLuid(kIgpu) + ".3d.percent");
    ASSERT_NE(ig, nullptr);
    EXPECT_EQ(ig->status, MetricStatus::Ok);
    EXPECT_EQ(*ig->value, 0.0) << "a measured 0 % is a value";
    EXPECT_EQ(find(t, "gpu.process.engine"), nullptr);
}

TEST(SensorEngineTest, GpuEngineGroupWithAPrimingInstanceIsNotCollected) {
    Fixture f;
    f.start();
    f.src.pdh.gpuEngine.items = {
        {engineInstance(kPid, kRtx, 0, "3D"), okD(30)},
        {engineInstance(kPid, kRtx, 1, "3D"), Measured<double>::missing(MetricStatus::NotCollected, "priming: scripted")},
    };
    const auto t = f.tick(0.0);
    const auto* s = find(t, "gpu.process.engine." + formatCanonicalLuid(kRtx) + ".3d.percent");
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->status, MetricStatus::NotCollected) << "a partial sum would under-report";
    EXPECT_FALSE(s->value.has_value());
}

TEST(SensorEngineTest, AnImpossibleEngineReadingIsInvalidNotAValue) {
    Fixture f;
    f.start();
    f.src.pdh.gpuEngine.items = {
        {engineInstance(kPid, kRtx, 0, "3D"), okD(1.0e14)},   // what a counter that went backwards looks like
        {engineInstance(kPid, kRtx, 12, "Copy"), okD(125)},        // drivers do report above 100 % per engine
    };
    const auto t = f.tick(0.0);
    const std::string rtx = formatCanonicalLuid(kRtx);
    const auto* d3 = find(t, "gpu.process.engine." + rtx + ".3d.percent");
    ASSERT_NE(d3, nullptr);
    EXPECT_EQ(d3->status, MetricStatus::Invalid);
    EXPECT_FALSE(d3->value.has_value());
    EXPECT_EQ(*find(t, "gpu.process.engine." + rtx + ".copy.percent")->value, 125.0);
}

TEST(SensorEngineTest, NoEngineInstancesYetIsAnExplicitNotCollectedSample) {
    Fixture f;
    f.start();
    const auto t = f.tick(0.0);
    const auto* s = find(t, "gpu.process.engine");
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->status, MetricStatus::NotCollected);
    EXPECT_NE(s->reason.find("4242"), std::string::npos);
    const auto* m = find(t, "gpu.process.memory_dedicated_bytes");
    ASSERT_NE(m, nullptr);
    EXPECT_EQ(m->status, MetricStatus::NotCollected);
    f.src.pdh.gpuEngine.status = MetricStatus::Unsupported;
    f.src.pdh.gpuEngine.reason = "the Windows counter 'GPU Engine / Utilization Percentage' does not exist on this system";
    const auto t1 = f.tick(1.0);
    EXPECT_EQ(find(t1, "gpu.process.engine")->status, MetricStatus::Unsupported);
    expectValueIffOk(f.out);
}

TEST(SensorEngineTest, GpuProcessAndAdapterMemoryAreLabelledSeparately) {
    Fixture f;
    f.start();
    const std::string rtx = formatCanonicalLuid(kRtx);
    f.src.pdh.gpuProcessDedicated.items = {{"pid_4242_luid_0x00000000_0x000156A2_phys_0", okD(2.0e9)},
                                           {"pid_9999_luid_0x00000000_0x000156A2_phys_0", okD(7.0e9)}};
    f.src.pdh.gpuProcessShared.items = {{"pid_4242_luid_0x00000000_0x000156A2_phys_0", okD(1.5e8)}};
    f.src.pdh.gpuAdapterDedicated.items = {{"luid_0x00000000_0x0001896A_phys_0", okD(1)}, {"luid_0x00000000_0x000156A2_phys_0", okD(9.0e9)}};
    f.src.pdh.gpuAdapterShared.items = {{"luid_0x00000000_0x000156A2_phys_0", okD(3.0e8)}};
    const auto t = f.tick(0.0);
    const auto* pd = find(t, "gpu.process.memory_dedicated_bytes." + rtx);
    ASSERT_NE(pd, nullptr);
    EXPECT_EQ(*pd->value, 2.0e9);
    EXPECT_NE(pd->reason.find("OS-reported"), std::string::npos);
    EXPECT_EQ(*find(t, "gpu.process.memory_shared_bytes." + rtx)->value, 1.5e8);
    const auto* ad = find(t, "gpu.adapter." + rtx + ".memory_dedicated_bytes");
    ASSERT_NE(ad, nullptr);
    EXPECT_EQ(*ad->value, 9.0e9);
    EXPECT_EQ(ad->scope, MetricScope::Device);
    EXPECT_NE(ad->reason.find("device aggregate"), std::string::npos);
    EXPECT_EQ(*find(t, "gpu.adapter." + rtx + ".memory_shared_bytes")->value, 3.0e8);
}

TEST(SensorEngineTest, PdhWildcardsAreReexpandedEveryTickForTenSecondsThenEveryTenSeconds) {
    Fixture f;
    f.start();
    for (int s = 0; s < 40; ++s) f.tick(s * 1.0);
    ASSERT_EQ(f.src.reexpandRequests.size(), 40u);
    std::vector<int> expanded;
    for (int s = 0; s < 40; ++s)
        if (f.src.reexpandRequests[static_cast<std::size_t>(s)]) expanded.push_back(s);
    const std::vector<int> expected = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 19, 29, 39};
    EXPECT_EQ(expanded, expected);
    EXPECT_EQ(f.engine->pdhExpansionsRequested(), static_cast<int>(expected.size()));
}

TEST(SensorEngineTest, FastReexpansionStopsOnceTheProcessAppearsInTheEngineCounters) {
    Fixture f;
    f.start();
    for (int s = 0; s < 3; ++s) f.tick(s * 1.0);   // not listed yet: expanded on every tick
    f.src.pdh.gpuEngine.items = {{engineInstance(kPid, kRtx, 0, "3D"), okD(1)}};
    for (int s = 3; s < 30; ++s) f.tick(s * 1.0);
    std::vector<int> expanded;
    for (int s = 0; s < 30; ++s)
        if (f.src.reexpandRequests[static_cast<std::size_t>(s)]) expanded.push_back(s);
    // Ticks 0-2 (not listed), tick 3 (the tick that first sees the instance still asked before the data arrived), then every 10 s.
    const std::vector<int> expected = {0, 1, 2, 3, 13, 23};
    EXPECT_EQ(expanded, expected);
}

TEST(SensorEngineTest, AttributionIsFedFromTheEngineGroupsAndReportsOnChange) {
    Fixture f;
    f.start();
    auto activity = [&](double rtx3d) {
        f.src.pdh.gpuEngine.items = {{engineInstance(kPid, kRtx, 0, "3D"), okD(rtx3d)}, {engineInstance(kPid, kIgpu, 0, "Copy"), okD(4)}};
    };
    activity(50);
    f.tick(0.0);
    f.tick(1.0);
    EXPECT_TRUE(f.attributions.empty());
    f.tick(2.0);
    ASSERT_EQ(f.attributions.size(), 1u);
    EXPECT_EQ(f.attributions[0].first, "verified");
    EXPECT_EQ(f.attributions[0].second["selected_adapter_key"], kKey);
    f.tick(3.0);
    f.tick(4.0);
    EXPECT_EQ(f.attributions.size(), 1u);
    const auto fin = f.engine->finishAttribution(ElapsedNs{5 * kSec});
    EXPECT_EQ(fin.status, AttributionStatus::Verified);
    EXPECT_EQ(fin.evidence["ticks_observed"], 5);
}

TEST(SensorEngineTest, UnavailableEngineCountersLeaveAttributionUndecided) {
    Fixture f;
    f.src.pdh.gpuEngine.status = MetricStatus::Denied;
    f.src.pdh.gpuEngine.reason = "Windows denied this process access to the counter";
    f.start();
    for (int i = 0; i < 6; ++i) f.tick(i * 1.0);
    EXPECT_TRUE(f.attributions.empty());
    const auto fin = f.engine->finishAttribution(ElapsedNs{6 * kSec});
    EXPECT_EQ(fin.status, AttributionStatus::Ambiguous);
    EXPECT_EQ(fin.evidence["ticks_observed"], 0);
}

TEST(SensorEngineTest, NoSampleEverCarriesAValueWithoutOkStatus) {
    Fixture f;
    f.start();
    f.src.procCpu = Measured<ProcessCpuTimes>::missing(MetricStatus::Denied, "denied");
    f.src.sysCpu = Measured<SystemCpuTimes>::missing(MetricStatus::Unsupported, "unsupported");
    f.src.procMem = Measured<ProcessMemoryCounters>::missing(MetricStatus::Lost, "gone");
    f.src.sysMem = Measured<SystemMemoryCounters>::missing(MetricStatus::Invalid, "bad");
    f.src.procIo = Measured<ProcessIoTotals>::missing(MetricStatus::Denied, "protected");
    for (int i = 0; i < 3; ++i) f.tick(i * 1.0);
    EXPECT_FALSE(f.out.empty());
    expectValueIffOk(f.out);
    for (const auto& s : f.out) {
        if (s.metricId.starts_with("cpu.") || s.metricId.starts_with("memory.") || s.metricId.starts_with("io."))
            EXPECT_NE(s.status, MetricStatus::Ok) << s.metricId;
    }
}

}  // namespace
}  // namespace ludoris::capture
