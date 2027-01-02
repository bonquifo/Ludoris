// The performance screens over SYNTHETIC sessions in temp stores. Every number here is test input, not a measurement.
#include "application/estimate.h"
#include "application/findings.h"
#include "application/format.h"
#include "application/report.h"
#include "application/sessions.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

const Now kNow{UtcMicros(100'000), 0};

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

TEST(History, ARetestIsARunThatChangedOneSettingAndDetailedRunsAreFollowUps) {
    World w("app-history");
    const auto baseline = w.record(10.0, conditions(1.0), 0.96);
    const auto retest = w.record(8.0, conditions(0.5), 0.96);
    w.record(10.0, conditions(1.0), 0.96, 3000, -1, SessionKind::Detailed);
    const auto view = loadHistory(*w.store, w.game, kNow);
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    ASSERT_EQ(view.value().groups.size(), 1u);
    EXPECT_EQ(view.value().groups[0].title, std::string("Same route") + kDot + "bench");
    const auto& runs = view.value().groups[0].runs;
    ASSERT_EQ(runs.size(), 3u);
    EXPECT_EQ(runs[0].role, RunRole::FollowUp);                     // newest first
    EXPECT_EQ(runs[1].role, RunRole::Retest);
    EXPECT_EQ(runs[2].role, RunRole::Baseline);
    EXPECT_EQ(runs[1].compareWith, baseline);
    ASSERT_TRUE(view.value().latestRetest.has_value());
    EXPECT_EQ(view.value().latestRetest->second, retest);
    ASSERT_TRUE(runs[2].avgFps.has_value());
    EXPECT_NEAR(*runs[2].avgFps, 100.0, 1e-6);
    EXPECT_FALSE(view.value().retainRaw);
}

TEST(Report, ShowsMeasuredFiguresAndPointsAtTheLongestStall) {
    World w("app-report");
    auto c = conditions(1.0);
    c.targetFps = 60;
    const auto session = w.record(10.0, c, 0.96, 3000, 1500);
    const auto view = loadReport(*w.store, session);
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    const auto& r = view.value();
    EXPECT_EQ(r.targetFps, 60.0);
    ASSERT_TRUE(r.avgFps.has_value());
    EXPECT_NEAR(*r.p99Ms, 10.0, 1e-6);
    ASSERT_EQ(r.spikes.size(), 1u);
    EXPECT_NEAR(r.spikes[0].ms, 80.0, 1e-6);
    // The stall rate is the time of that one frame over the time recorded.
    ASSERT_TRUE(r.stallShare.has_value());
    EXPECT_NEAR(*r.stallShare, 0.080 / r.seconds, 1e-9);
    ASSERT_TRUE(r.inspectSeconds.has_value());
    EXPECT_NEAR(*r.inspectSeconds, 15.08, 0.01);
    EXPECT_NE(r.headlineText.find("80.0 ms"), std::string::npos);
    EXPECT_NEAR(*r.gpuBusyShare, 0.96, 1e-6);
    EXPECT_FALSE(r.chart.empty());
    EXPECT_FALSE(r.vramPeakBytes.has_value());                      // nothing recorded it: absent, not zero
    EXPECT_EQ(r.vramTotalBytes, 16LL << 30);
}

TEST(Trace, AlignsTracksOnTheStallAndDoesNotClaimACause) {
    World w("app-trace");
    const auto session = w.record(10.0, conditions(1.0), 0.96, 3000, 1500);
    const auto view = loadTrace(*w.store, session);
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    const auto& t = view.value();
    EXPECT_NEAR(t.toSeconds - t.fromSeconds, 4.0, 1e-9);
    ASSERT_TRUE(t.selectedMs.has_value());
    EXPECT_NEAR(*t.selectedMs, 80.0, 1e-6);
    ASSERT_EQ(t.tracks.size(), 4u);
    EXPECT_TRUE(t.tracks[0].available && t.tracks[1].available);
    EXPECT_FALSE(t.tracks[2].available);                            // no process CPU readings were stored
    EXPECT_EQ(t.tracks[2].note, "not collected");
    EXPECT_FALSE(t.coincided.empty());
    EXPECT_EQ(t.causeTag, "Needs another test");

    TraceRequest ordinary;
    ordinary.centerSeconds = 5.0;
    const auto calm = loadTrace(*w.store, session, ordinary);
    ASSERT_TRUE(calm.ok());
    EXPECT_TRUE(calm.value().causeTag.empty());
}

TEST(Findings, OffersOneChangeAndKeepsUnexplainedStallsUnresolved) {
    World w("app-findings");
    const auto session = w.record(10.0, conditions(1.0), 0.96, 3000, 1500);
    const auto view = loadFindings(*w.store, session);
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    const auto& f = view.value();
    ASSERT_FALSE(f.findings.empty());
    EXPECT_EQ(f.findings[0].ruleId, "D01");
    ASSERT_TRUE(f.next.has_value());
    EXPECT_EQ(f.next->title, "Lower render resolution");
    EXPECT_EQ(f.next->settings[0].second, "2560 \xC3\x97 1440");
    const auto unresolved = std::find_if(f.findings.begin(), f.findings.end(),
                                         [](const FindingRow& r) { return r.badge == Badge::Unresolved; });
    ASSERT_NE(unresolved, f.findings.end());
    EXPECT_NE(unresolved->text.find("80.0 ms"), std::string::npos);
    EXPECT_FALSE(f.notChecked.empty());
}

TEST(Retest, ReportsBothMeasuresAndSaysOnePairIsNotProof) {
    World w("app-retest");
    const auto before = w.record(10.0, conditions(1.0), 0.96);
    const auto after = w.record(8.0, conditions(0.5), 0.96);
    const auto view = loadRetest(*w.store, before, after);
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    const auto& r = view.value();
    EXPECT_EQ(r.tag, "One setting changed");
    EXPECT_NE(r.sameText.find("render scale"), std::string::npos);
    ASSERT_EQ(r.metrics.size(), 2u);
    EXPECT_NEAR(*r.metrics[0].percent, 25.0, 1e-6);
    EXPECT_EQ(r.headline, "Faster overall and in the slow frames");
    EXPECT_NE(r.text.find("one pair"), std::string::npos);
}

TEST(Estimate, ShowsNoNumberWithoutComparableRuns) {
    World w("app-estimate");
    auto wanted = conditions(1.0);
    wanted.targetFps = 60;
    const auto none = loadEstimate(*w.store, w.game, wanted);
    ASSERT_TRUE(none.ok()) << none.error().technicalDetail;
    EXPECT_EQ(none.value().figure.kind, FigureKind::None);
    EXPECT_TRUE(none.value().figure.text.empty());
    EXPECT_TRUE(none.value().verdict.empty());
    EXPECT_EQ(none.value().basis, "No comparable sessions: record a baseline");

    for (const double ms : {10.0, 10.5, 9.5}) w.record(ms, conditions(1.0), 0.96);
    const auto measured = loadEstimate(*w.store, w.game, wanted);
    ASSERT_TRUE(measured.ok()) << measured.error().technicalDetail;
    const auto& e = measured.value();
    EXPECT_EQ(e.figure.kind, FigureKind::Measured);
    EXPECT_EQ(e.figure.runs, 3);
    EXPECT_NEAR(*e.figure.low, 1000.0 / 10.5, 0.1);
    EXPECT_NEAR(*e.figure.high, 1000.0 / 9.5, 0.1);
    EXPECT_NE(e.verdict.find("met in every"), std::string::npos);
    EXPECT_FALSE(e.limitedEvidence);
    EXPECT_EQ(e.subtitle, "Synthetic Game / Test Card");

    const auto last = lastConditions(*w.store, w.game);
    ASSERT_TRUE(last.ok());
    EXPECT_EQ(last.value().routeId, "bench");
}

TEST(CompareBuilds, ACardWithoutRecordingsGetsNoFigure) {
    World w("app-compare");
    const auto empty = loadCompare(*w.store, w.game);
    ASSERT_TRUE(empty.ok()) << empty.error().technicalDetail;
    EXPECT_TRUE(empty.value().rows.empty());
    EXPECT_FALSE(empty.value().missing.empty());

    w.record(10.0, conditions(1.0), 0.96);
    const auto view = loadCompare(*w.store, w.game, {"Imaginary Card"});
    ASSERT_TRUE(view.ok()) << view.error().technicalDetail;
    const auto& c = view.value();
    ASSERT_EQ(c.rows.size(), 2u);
    EXPECT_TRUE(c.rows[0].thisPc);
    EXPECT_EQ(c.rows[0].name, "Test Card");
    EXPECT_EQ(c.rows[0].figure.kind, FigureKind::Measured);
    EXPECT_EQ(c.rows[1].figure.kind, FigureKind::None);
    EXPECT_NE(c.missing.find("Imaginary Card"), std::string::npos);
    EXPECT_EQ(c.fixed[0].second, "Test CPU 8-Core");
}

}  // namespace
