// Guided experiments over SYNTHETIC sessions in temp stores: only the named change may differ. Every number is test input.
#include "application/experiments.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

constexpr const char* kAdapter = "pci:0000:01:00.0";

TestConditions conditions(double renderScale = 1.0, const std::string& notes = "") {
    TestConditions c;
    c.routeId = "bench";
    c.routeNotes = notes;
    c.width = {2560, ValueSource::Manual};
    c.height = {1440, ValueSource::Manual};
    c.renderScale = {renderScale, ValueSource::Manual};
    c.qualityPreset = {"High", ValueSource::Manual};
    c.upscaler = {UpscalerMode::Native, ValueSource::Manual};
    c.frameGeneration = {OnOffUnknown::Off, ValueSource::Manual};
    c.rayTracing = {RayTracingMode::Off, ValueSource::Manual};
    c.vsync = {OnOffUnknown::Off, ValueSource::Manual};
    c.capMode = CapMode::Uncapped;
    return c;
}

// One store with one game, an inspected build and a hardware snapshot.
struct World {
    ::ludoris::testing::TempDir dir;
    std::unique_ptr<Store> store;
    GameId game;
    BuildId build;
    SnapshotId snapshot;
    int recorded = 0;

    explicit World(const char* tag, const std::string& name = "Synthetic Game", const std::string& gamePath = "") : dir(tag) {
        auto opened = Store::open(dir.path() / "data");
        EXPECT_TRUE(opened.ok()) << opened.error().technicalDetail;
        store = std::move(opened).value();
        GameRow row;
        row.profile.id = game = newId<GameTag>();
        row.profile.displayName = name;
        if (!gamePath.empty()) {
            row.profile.selectedPath = gamePath;
            row.profile.rememberPath = true;
        }
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(1);
        row.pathIdentity = std::string(64, 'a');
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), row).ok());
        GameBuild b;
        b.id = build = newId<BuildTag>();
        b.gameId = game;
        b.sha256 = std::string(64, 'b');
        b.fileSize = ByteCount(1000);
        b.modifiedUtc = UtcMicros(1);
        EXPECT_TRUE(builds::insert(g.db(), b, UtcMicros(1)).ok());

        HardwareSnapshot s;
        s.id = snapshot = newId<SnapshotTag>();
        s.collectedUtc = UtcMicros(1);
        s.osBuild = "10.0.26300.1";
        s.cpu.brand = "Test CPU 8-Core";
        s.cpu.family = 25;
        s.cpu.physicalCores = 8;
        s.cpu.logicalProcessors = 16;
        s.memory.installedPhysicalBytes = Measured<std::int64_t>::ok(32LL * 1024 * 1024 * 1024);
        MemoryModule m;
        m.configuredSpeedMtPerS = Measured<int>::ok(6000);
        s.memory.modules = {m, m};
        GpuInfo gpu;
        gpu.adapterKey = kAdapter;
        gpu.name = "Test Card";
        gpu.vendorId = 0x10de;
        gpu.deviceId = 0x1234;
        gpu.dedicatedVramBytes = Measured<std::int64_t>::ok(16LL * 1024 * 1024 * 1024);
        gpu.driverVersion = Measured<std::string>::ok("600.00");
        s.gpus = {gpu};
        StorageInfo disk;
        disk.volume = "C:";
        disk.busType = Measured<std::string>::ok("NVMe");
        disk.mediaType = Measured<std::string>::ok("SSD");
        s.storage = {disk};
        s.formFactor = Measured<std::string>::ok("desktop");
        EXPECT_TRUE(snapshots::insert(g.db(), s).ok());
    }

    // A completed session of `frames` intervals of `ms`, with the GPU busy for `gpuShare` of each.
    SessionId record(double ms, const TestConditions& c, double gpuShare = 0.5, int frames = 3000, int stallAt = -1,
                     SessionKind kind = SessionKind::Baseline) {
        auto g = store->lock();
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.buildId = build;
        s.snapshotId = snapshot;
        s.state = CaptureState::Completed;
        s.completeness = "complete";
        s.kind = kind;
        s.adapterKey = kAdapter;
        s.startUtc = UtcMicros(1000 + 1000 * ++recorded);
        s.conditions = c;
        s.captureProfile = {{"sampleIntervalMs", 1000}, {"scopes", CaptureScopes{}}};
        s.providerVersions = {{"presentmon", {{"tool", "PresentMon"}, {"version", "2.6.1"}}}};
        s.createdUtc = s.updatedUtc = UtcMicros(1);
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        const auto sid = sessions::sid(g.db(), s.id).value();
        StreamRow stream;
        stream.id = newId<StreamTag>().toString();
        stream.swapchainKey = "0x1";
        stream.domain = FrameDomain::AppFrame;
        stream.attribution = {{"status", "verified"}};
        const auto streamSid = capture_rows::insertStream(g.db(), s.id, stream).value();
        auto tx = Transaction::begin(g.db());
        double elapsedMs = 0;
        for (int i = 0; i < frames; ++i) {
            const double duration = i == stallAt ? 80.0 : ms;
            elapsedMs += duration;
            FrameRow f;
            f.seq = i;
            f.elapsedNs = static_cast<std::int64_t>(elapsedMs * 1e6);
            f.durationMs = duration;
            f.gpuBusyMs = ms * gpuShare;
            f.cpuBusyMs = duration * 0.3;
            EXPECT_TRUE(capture_rows::insertFrame(g.db(), sid, streamSid, f).ok());
        }
        ChannelRow util{0, MetricScope::Device, kAdapter, "gpu.pci_0000_01_00_0.utilization_percent", "percent", "nvml"};
        EXPECT_TRUE(capture_rows::insertChannel(g.db(), sid, util).ok());
        for (int i = 0; i < static_cast<int>(frames * ms / 1000.0); ++i) {
            SensorRow r;
            r.seq = i;
            r.startNs = i * 1'000'000'000LL;
            r.endNs = r.startNs + 1'000'000'000LL;
            r.value = 99.0;
            r.status = MetricStatus::Ok;
            EXPECT_TRUE(capture_rows::insertSensor(g.db(), sid, r).ok());
        }
        EXPECT_TRUE(tx.value().commit().ok());
        return s.id;
    }

    std::int64_t count(const std::string& sql) {
        auto g = store->lock();
        return g.db().scalarInt(sql).value();
    }
};

Result<ExperimentView> run(World& w, const std::string& kind, const SessionId& first, const SessionId& second) {
    auto started = startExperiment(*w.store, w.game, kind, first);
    if (!started) return started.error();
    return finishExperiment(*w.store, started.value(), second);
}

TEST(Experiments, AClearRiseAfterTheNamedChange) {
    World w("exp-gpu");
    const auto first = w.record(10.0, conditions(1.0), 0.96);
    const auto second = w.record(8.0, conditions(0.5), 0.96);
    const auto view = run(w, "gpu_limit", first, second);
    ASSERT_TRUE(view.ok()) << view.error().userMessage;
    EXPECT_TRUE(view.value().done);
    EXPECT_NE(view.value().summary.find("graphics card seems to set"), std::string::npos) << view.value().summary;
}

TEST(Experiments, AnotherChangedSettingIsRefusedAndNothingStored) {
    World w("exp-extra");
    const auto first = w.record(10.0, conditions(1.0), 0.96);
    auto other = conditions(0.5);
    other.vsync = {OnOffUnknown::On, ValueSource::Manual};
    const auto second = w.record(8.0, other, 0.96);
    const auto view = run(w, "gpu_limit", first, second);
    ASSERT_FALSE(view.ok());
    EXPECT_NE(view.error().userMessage.find("vsync"), std::string::npos) << view.error().userMessage;
    EXPECT_EQ(w.count("SELECT COUNT(*) FROM experiments WHERE verdict_json IS NOT NULL;"), 0);
}

TEST(Experiments, ADifferenceWithinTheNoiseIsNoClearChange) {
    World w("exp-noise");
    const auto first = w.record(10.0, conditions(1.0), 0.96);
    const auto second = w.record(9.95, conditions(0.5), 0.96);
    const auto view = run(w, "gpu_limit", first, second);
    ASSERT_TRUE(view.ok()) << view.error().userMessage;
    EXPECT_NE(view.value().summary.find("No clear change"), std::string::npos) << view.value().summary;
}

TEST(Experiments, AChangeThatCannotBeConfirmedIsNotClear) {
    World w("exp-unseen");
    const auto first = w.record(10.0, conditions(1.0), 0.96);
    const auto second = w.record(8.0, conditions(1.0), 0.96);
    const auto view = run(w, "gpu_limit", first, second);
    ASSERT_TRUE(view.ok()) << view.error().userMessage;
    EXPECT_NE(view.value().summary.find("could not be confirmed"), std::string::npos) << view.value().summary;
}

}  // namespace
