// The flow of a recording, over SYNTHETIC sessions in temp stores. Every number here is test input, not a measurement.
#include "application/engine_section.h"
#include "application/flow.h"
#include "application/game_analysis.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {

using namespace ludoris;
using namespace ludoris::application;
using namespace ludoris::storage;

constexpr const char* kAdapter = "pci:0000:01:00.0";

struct Options {
    double ms = 10.0;
    double gpuShare = 0.96;
    double gpuUtil = 99.0;
    double cpuShare = 0.3;
    bool nvml = true;
    int stallAt = -1;
    bool videoMemory = false;   // Windows' counts for two adapters, and the recorded adapter's own total
    bool resolution = false;
    bool generated = false;     // every second frame is a generated one, with next to no processor or graphics time
    bool latency = false;       // PC Latency readings, one in ten of them a stale marker
};

struct World {
    ludoris::testing::TempDir dir{"flow"};
    std::unique_ptr<Store> store;
    GameId game;
    BuildId build;
    SnapshotId snapshot;
    int recorded = 0;

    World() {
        store = std::move(Store::open(dir.path() / "data")).value();
        auto g = store->lock();
        GameRow row;
        row.profile.id = game = newId<GameTag>();
        row.profile.displayName = "Synthetic Game";
        row.profile.selectedPath = "C:\\Games\\Synthetic\\game.exe";
        row.profile.rememberPath = true;
        row.profile.createdUtc = row.profile.updatedUtc = UtcMicros(1);
        row.pathIdentity = std::string(64, 'a');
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
        s.cpu.brand = "Test CPU 8-Core";
        s.cpu.physicalCores = 8;
        s.cpu.logicalProcessors = 16;
        GpuInfo gpu;
        gpu.adapterKey = kAdapter;
        gpu.name = "Test Card";
        gpu.isNvidia = true;
        gpu.dedicatedVramBytes = Measured<std::int64_t>::ok(16LL << 30);
        gpu.powerLimitWatts = Measured<double>::ok(300.0);
        s.gpus = {gpu};
        StorageInfo disk;
        disk.volume = "C:";
        disk.busType = Measured<std::string>::ok("NVMe");
        s.storage = {disk};
        EXPECT_TRUE(snapshots::insert(g.db(), s).ok());
    }

    SessionId record(const Options& o = {}, int frames = 3000) {
        auto g = store->lock();
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.buildId = build;
        s.snapshotId = snapshot;
        s.state = CaptureState::Completed;
        s.completeness = "complete";
        s.adapterKey = kAdapter;
        s.startUtc = UtcMicros(1000 + 1000 * ++recorded);
        TestConditions c;
        c.capMode = CapMode::Uncapped;
        if (o.resolution) {
            c.width = {2560, ValueSource::Detected, "test"};
            c.height = {1440, ValueSource::Detected, "test"};
        }
        s.conditions = c;
        s.captureProfile = {{"sampleIntervalMs", 1000}, {"scopes", CaptureScopes{}}};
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
            // Uneven like a real game, so that no frame rate looks like a cap; the average stays at `ms`.
            const double uneven = o.ms * (0.8 + 0.4 * std::fmod(i * 0.6180339887, 1.0));
            const bool cheap = o.generated && i % 2 == 1;
            const double duration = i == o.stallAt ? 80.0 : cheap ? 0.3 : uneven;
            elapsedMs += duration;
            FrameRow f;
            f.seq = i;
            f.elapsedNs = static_cast<std::int64_t>(elapsedMs * 1e6);
            f.durationMs = duration;
            f.gpuBusyMs = cheap ? 0.1 : duration * o.gpuShare;
            f.cpuBusyMs = cheap ? 0.06 : duration * o.cpuShare;
            if (o.latency) f.pcLatencyMs = i % 10 == 0 ? 60'000.0 : 30.0;
            EXPECT_TRUE(capture_rows::insertFrame(g.db(), sid, streamSid, f).ok());
        }
        const int seconds = static_cast<int>(elapsedMs / 1000.0);
        const auto channel = [&](int ordinal, MetricScope scope, const std::string& entity, const std::string& metric,
                                 const std::string& unit, auto valueAt) {
            ChannelRow row{ordinal, scope, entity, metric, unit, "test"};
            EXPECT_TRUE(capture_rows::insertChannel(g.db(), sid, row).ok());
            for (int i = 0; i < seconds; ++i) {
                SensorRow r;
                r.channelId = ordinal;
                r.seq = i;
                r.startNs = i * 1'000'000'000LL;
                r.endNs = r.startNs + 1'000'000'000LL;
                r.value = valueAt(i);
                r.status = MetricStatus::Ok;
                EXPECT_TRUE(capture_rows::insertSensor(g.db(), sid, r).ok());
            }
        };
        if (o.nvml) {
            channel(0, MetricScope::Device, kAdapter, "gpu.pci_0000_01_00_0.utilization_percent", "percent", [&](int) { return o.gpuUtil; });
            channel(1, MetricScope::Device, kAdapter, "gpu.pci_0000_01_00_0.power_w", "watts",
                    [&](int i) { return i < seconds / 2 ? 100.0 : 200.0; });
            channel(2, MetricScope::Device, kAdapter, "gpu.pci_0000_01_00_0.clock_event_reasons", "bitmask",
                    [&](int i) { return i < seconds / 2 ? 0.0 : 4.0; });
        }
        channel(3, MetricScope::System, "", "cpu.system.percent", "percent", [](int) { return 40.0; });
        channel(4, MetricScope::Process, "7", "cpu.process.percent_of_system", "percent", [](int) { return 25.0; });
        channel(5, MetricScope::Process, "7", "cpu.process.cores", "core_equivalents", [](int) { return 4.0; });
        if (o.videoMemory) {
            // The adapter that reads zero comes first, as it did in the recording this was found in.
            channel(6, MetricScope::Process, "7", "gpu.process.memory_dedicated_bytes.0x1", "bytes", [](int) { return 0.0; });
            channel(7, MetricScope::Process, "7", "gpu.process.memory_dedicated_bytes.0x2", "bytes", [](int) { return 4e9; });
            channel(8, MetricScope::Device, "0x2", "gpu.adapter.0x2.memory_dedicated_bytes", "bytes", [](int) { return 6e9; });
        }
        EXPECT_TRUE(tx.value().commit().ok());
        return s.id;
    }

    void addFinding(const SessionId& session, const std::string& rule, const std::string& confidence, double fromSeconds, double toSeconds) {
        auto g = store->lock();
        auto st = g.db().prepare("INSERT INTO findings(id, session_id, window_start_ns, window_end_ns, rule_id, rule_version, classification, "
                                 "severity, confidence, alternatives_json, retest_json, explanation_json, created_utc) "
                                 "VALUES(?,?,?,?,?,'t','t','warning',?,'[]','[]',?,1);");
        const std::string id = newUuid().toString();
        const auto from = static_cast<std::int64_t>(fromSeconds * 1e9), to = static_cast<std::int64_t>(toSeconds * 1e9);
        const nlohmann::json doc = {{"id", id},     {"ruleId", rule},   {"state", "triggered"}, {"title", "Finding " + rule},
                                    {"severity", "warning"}, {"confidence", confidence}, {"startNs", from}, {"endNs", to}};
        st.value().bind(1, id).bind(2, session.toString()).bind(3, from).bind(4, to).bind(5, rule).bind(6, confidence).bind(7, doc.dump());
        EXPECT_TRUE(st.value().run().ok());
    }
};

TEST(Flow, AGraphicsBoundRecordingSaysTheCardSetThePace) {
    World w;
    const auto session = w.record();
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    const auto& f = view.value();
    EXPECT_EQ(f.paceBy, "gpu") << f.paceText;
    ASSERT_EQ(f.parts.size(), 7u);
    EXPECT_EQ(f.parts.front().id, "disk");
    const auto* gpu = f.part("gpu");
    ASSERT_NE(gpu, nullptr);
    EXPECT_EQ(gpu->componentId, "gpu0");
    EXPECT_NEAR(*gpu->find("gpu.util")->average, 99.0, 1e-9);
    EXPECT_NEAR(*gpu->find("gpu.power")->maximum, 200.0, 1e-9);
    EXPECT_NEAR(*gpu->find("gpu.held_power")->average, 50.0, 2.0);
    EXPECT_EQ(*gpu->find("gpu.vram_total")->average, static_cast<double>(16LL << 30));
    EXPECT_FALSE(gpu->find("gpu.vram")->average) << "video memory was not recorded";
    EXPECT_EQ(gpu->find("gpu.vram")->status, MetricStatus::NotCollected);
    EXPECT_EQ(flowValueText(*gpu->find("gpu.vram")), "\xE2\x80\x94");
    EXPECT_NEAR(*f.part("other")->find("other.cpu")->average, 15.0, 1e-9);
    EXPECT_NEAR(*f.part("display")->find("display.drawn")->average, 100.0, 1.0);
    EXPECT_FALSE(f.part("display")->find("display.shown")->average);
    EXPECT_FALSE(f.series.empty());
    EXPECT_NEAR(*f.series.front().gpuPercent, 99.0, 1e-9);
    EXPECT_TRUE(std::any_of(f.marks.begin(), f.marks.end(), [](const FlowMark& m) { return m.ruleId == "D01" && m.partId == "gpu"; }));
    const nlohmann::json j = f;
    EXPECT_EQ(j["pace"]["by"], "gpu");
    EXPECT_TRUE(j["parts"][0]["values"][0]["average"].is_null());
}

TEST(Flow, AProcessorBoundRecordingSaysTheProcessorSetThePace) {
    World w;
    Options o;
    o.gpuShare = 0.3;
    o.gpuUtil = 40.0;
    o.cpuShare = 0.97;   // the processor side is busy for nearly the whole of each frame
    const auto session = w.record(o);
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view);
    EXPECT_EQ(view.value().paceBy, "cpu") << view.value().paceText;
}

TEST(Flow, FindingsMarkTheirPartsAndAWindowNarrowsTheNumbers) {
    World w;
    const auto session = w.record();
    ASSERT_TRUE(loadFlow(*w.store, session));   // analysed once, then a storage stall is added by hand
    w.addFinding(session, "D06", "likely", 20, 25);
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view);
    const auto marked = [&](const char* rule, const char* part) {
        return std::any_of(view.value().marks.begin(), view.value().marks.end(),
                           [&](const FlowMark& m) { return m.ruleId == rule && m.partId == part; });
    };
    EXPECT_TRUE(marked("D06", "disk"));

    const auto narrowed = loadFlow(*w.store, session, {FlowWindow::Kind::Finding, 0, 0, "D06"});
    ASSERT_TRUE(narrowed) << narrowed.error().userMessage;
    EXPECT_NEAR(narrowed.value().seconds, 5.0, 1e-6);
    EXPECT_NEAR(*narrowed.value().part("gpu")->find("gpu.power")->average, 200.0, 1e-9);

    const auto range = loadFlow(*w.store, session, {FlowWindow::Kind::Range, 2, 8, ""});
    ASSERT_TRUE(range);
    EXPECT_NEAR(*range.value().part("gpu")->find("gpu.power")->average, 100.0, 1e-9);
    EXPECT_FALSE(loadFlow(*w.store, session, {FlowWindow::Kind::Range, 8, 2, ""}));
    EXPECT_FALSE(loadFlow(*w.store, session, {FlowWindow::Kind::Finding, 0, 0, "D09"}));
}

TEST(Flow, TheSlowestMomentsAreTheSecondsHoldingTheSlowestFrames) {
    World w;
    Options o;
    o.stallAt = 1500;   // about second 15
    const auto session = w.record(o);
    const auto view = loadFlow(*w.store, session, {FlowWindow::Kind::Slowest, 0, 0, ""});
    ASSERT_TRUE(view);
    bool holds = false;
    for (const auto& [from, to] : view.value().intervals) holds = holds || (from <= 15.08 && 15.08 <= to);
    EXPECT_TRUE(holds);
    EXPECT_LT(view.value().seconds, view.value().recordingSeconds);
}

TEST(Flow, WithoutNvmlTheCardsNumbersAreAbsentWithAStatus) {
    World w;
    Options o;
    o.nvml = false;
    const auto session = w.record(o);
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view);
    const auto* util = view.value().part("gpu")->find("gpu.util");
    ASSERT_NE(util, nullptr);
    EXPECT_FALSE(util->average);
    EXPECT_EQ(util->status, MetricStatus::NotCollected);
    EXPECT_EQ(view.value().part("gpu")->find("gpu.held_power"), nullptr) << "no reasons were read, so none are listed";
}

TEST(GameFlow, AllRecordingsOfTheSetupAreAddedTogether) {
    World w;
    Options slow;
    slow.ms = 20.0;
    w.record({}, 18000);          // 180 s at 100 frames a second
    w.record(slow, 9000);         // 180 s at 50
    const auto flow = loadGameFlow(*w.store, w.game, {UtcMicros(100'000), 0});
    ASSERT_TRUE(flow) << flow.error().userMessage << flow.error().technicalDetail;
    const auto& f = flow.value();
    EXPECT_EQ(f.windowText, "All 2 recordings");
    EXPECT_NEAR(f.seconds, 360.0, 2.0);
    EXPECT_NEAR(*f.part("display")->find("display.drawn")->average, 75.0, 1.0);
    EXPECT_NEAR(*f.part("gpu")->find("gpu.util")->average, 99.0, 1e-9);
    EXPECT_EQ(f.paceBy, "gpu");
    EXPECT_EQ(f.paceText, "The graphics card set the pace in 2 of 2");
    EXPECT_TRUE(std::any_of(f.marks.begin(), f.marks.end(), [](const FlowMark& m) {
        return m.ruleId == "D01" && m.partId == "gpu" && m.recordings >= 1 && m.recordings <= m.of && m.of == 2;
    }));
    EXPECT_TRUE(f.series.empty());
}

TEST(Flow, TheGamesVideoMemoryIsTheCountForTheRecordedAdapter) {
    World w;
    Options o;
    o.videoMemory = true;
    const auto session = w.record(o, 18000);
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    EXPECT_NEAR(*view.value().part("gpu")->find("gpu.vram_game")->average, 4e9, 1.0);

    w.record(o, 18000);
    const auto pooled = loadGameFlow(*w.store, w.game, {UtcMicros(100'000), 0});
    ASSERT_TRUE(pooled) << pooled.error().userMessage << pooled.error().technicalDetail;
    const auto* game = pooled.value().part("gpu")->find("gpu.vram_game");
    EXPECT_NEAR(*game->average, 4e9, 1.0) << "the other adapter's zeros are not averaged in";
    EXPECT_NEAR(*game->maximum, 4e9, 1.0);
}

TEST(Flow, GeneratedFramesAreToldApartAndDoNotMakeTheGraphicsCardLookIdle) {
    World w;
    Options o;
    o.generated = true;
    o.cpuShare = 0.9;   // counted per present, the card would look idle for half of them and the processor busy
    const auto session = w.record(o, 36000);
    const auto view = loadFlow(*w.store, session);
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    const auto& f = view.value();
    EXPECT_EQ(f.paceBy, "gpu") << f.paceText;
    const auto* rendered = f.part("display")->find("display.rendered");
    ASSERT_NE(rendered, nullptr);
    EXPECT_NEAR(*rendered->average, 1000.0 / 10.3, 3.0);
    EXPECT_NEAR(*f.part("display")->find("display.drawn")->average, 2000.0 / 10.3, 4.0);
    const auto marked = [&](const char* rule) {
        return std::any_of(f.marks.begin(), f.marks.end(), [&](const FlowMark& m) { return m.ruleId == rule; });
    };
    EXPECT_TRUE(marked("D16"));
    EXPECT_FALSE(marked("D02")) << "the processor is not the limit";

    const auto game = loadGameAnalysis(*w.store, w.game, {UtcMicros(100'000), 0});
    ASSERT_TRUE(game);
    std::string verdict;
    for (const auto& line : game.value().result.verdict) verdict += line + " ";
    EXPECT_NE(verdict.find("generated frames included"), std::string::npos) << verdict;
    for (const auto& weakness : game.value().result.weaknesses) EXPECT_NE(weakness.id, "D16");
}

TEST(Flow, ARecordingWithoutGeneratedFramesIsNotSaidToHaveThem) {
    World w;
    const auto view = loadFlow(*w.store, w.record());
    ASSERT_TRUE(view);
    EXPECT_EQ(view.value().part("display")->find("display.rendered"), nullptr);
}

TEST(Flow, StaleLatencyReadingsAreLeftOut) {
    World w;
    Options o;
    o.latency = true;
    const auto view = loadFlow(*w.store, w.record(o));
    ASSERT_TRUE(view);
    const auto* latency = view.value().part("display")->find("display.pc_latency");
    ASSERT_NE(latency, nullptr);
    EXPECT_NEAR(*latency->average, 30.0, 0.01);
    EXPECT_NEAR(*latency->maximum, 30.0, 0.01);
}

TEST(GameAnalysisStore, ASetupSaysHowManyOfItsRecordingsStateNoSettings) {
    World w;
    Options stated;
    stated.resolution = true;
    w.record({}, 18000);
    w.record(stated, 18000);
    const auto view = loadGameAnalysis(*w.store, w.game, {UtcMicros(100'000), 0});
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    ASSERT_EQ(view.value().setupNames.size(), 1u);
    EXPECT_NE(view.value().setupNames[0].find("ettings not stated in 1 of 2 recordings"), std::string::npos) << view.value().setupNames[0];
}

TEST(GameAnalysisStore, ReadsEveryRecordingAndRemembersWhichOneIsLeftOut) {
    World w;
    const auto first = w.record({}, 18000);
    w.record({}, 18000);
    const Now now{UtcMicros(100'000), 0};
    auto view = loadGameAnalysis(*w.store, w.game, now);
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    EXPECT_EQ(view.value().gameName, "Synthetic Game");
    ASSERT_EQ(view.value().recordings.size(), 2u);
    EXPECT_EQ(view.value().result.numbers.recordings, 2);
    EXPECT_NEAR(*view.value().result.numbers.avgFps, 100.0, 1.0);
    ASSERT_EQ(view.value().setupNames.size(), 1u);
    EXPECT_NE(view.value().setupNames[0].find("ettings not stated"), std::string::npos);
    const nlohmann::json j = view.value();
    EXPECT_EQ(j["numbers"]["recordings"], 2);
    EXPECT_TRUE(j["numbers"]["shownFps"].is_null());

    ASSERT_TRUE(setIncludedInAnalysis(*w.store, first, false).ok());
    view = loadGameAnalysis(*w.store, w.game, now);
    ASSERT_TRUE(view);
    EXPECT_EQ(view.value().result.numbers.recordings, 1);
    ASSERT_EQ(view.value().result.leftOut.size(), 1u);
    EXPECT_EQ(view.value().result.leftOut[0].reason, "left out by you");
    ASSERT_TRUE(setIncludedInAnalysis(*w.store, first, true).ok());
    EXPECT_EQ(loadGameAnalysis(*w.store, w.game, now).value().result.numbers.recordings, 2);
}

TEST(GameAnalysisStore, TheStallRateIsTheTimeInStalledFramesOverTheRecordedTime) {
    World w;
    Options stall;
    stall.stallAt = 1500;
    w.record(stall, 18000);
    w.record({}, 18000);
    const auto view = loadGameAnalysis(*w.store, w.game, {UtcMicros(100'000), 0});
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    const auto& n = view.value().result.numbers;
    ASSERT_TRUE(n.stallShare);
    EXPECT_NEAR(*n.stallShare, 0.080 / n.seconds, 1e-9);
    EXPECT_NEAR(n.longestStallMs.value_or(0), 80.0, 1e-6);
    const nlohmann::json j = view.value();
    EXPECT_GT(j["numbers"]["stallShare"].get<double>(), 0.0);
}

TEST(GameAnalysisStore, ASecondConnectionReadsWhileTheStoreIsHeld) {
    World w;
    w.record({}, 18000);
    const Now now{UtcMicros(100'000), 0};
    auto opened = Store::open(w.dir.path() / "data", OpenMode::ReadOnlyExisting);
    ASSERT_TRUE(opened) << opened.error().technicalDetail;
    Store& reader = *opened.value();
    analyzePending(*w.store, reader, w.game);
    // What the window's thread would be doing: holding the store. Reading through the second connection does not wait for it.
    const auto held = w.store->lock();
    const auto view = loadGameAnalysis(reader, w.game, now);
    ASSERT_TRUE(view) << view.error().userMessage << view.error().technicalDetail;
    EXPECT_EQ(view.value().result.numbers.recordings, 1);
    const auto flow = loadGameFlow(reader, w.game, now);
    ASSERT_TRUE(flow) << flow.error().userMessage << flow.error().technicalDetail;
}

TEST(GameAnalysisStore, TheStampChangesOnlyWhenWhatThePagesShowChanges) {
    World w;
    const auto first = w.record({}, 18000);
    const Now now{UtcMicros(100'000), 0};
    ASSERT_TRUE(loadGameAnalysis(*w.store, w.game, now));   // analyses the recording
    const auto stamp = [&] { return gameStamp(*w.store, w.game, now).value(); };
    const std::string before = stamp();
    EXPECT_EQ(stamp(), before);
    ASSERT_TRUE(loadGameAnalysis(*w.store, w.game, now));
    EXPECT_EQ(stamp(), before) << "reading changes nothing";
    ASSERT_TRUE(setIncludedInAnalysis(*w.store, first, false).ok());
    EXPECT_NE(stamp(), before);
    ASSERT_TRUE(setIncludedInAnalysis(*w.store, first, true).ok());
    EXPECT_EQ(stamp(), before);
    w.record({}, 18000);
    EXPECT_NE(stamp(), before);
}

TEST(GameFlow, ARememberedFlowIsReadAgainWhenARecordingIsAdded) {
    World w;
    w.record({}, 18000);
    const Now now{UtcMicros(100'000), 0};
    const auto one = loadGameFlow(*w.store, w.game, now);
    ASSERT_TRUE(one) << one.error().userMessage << one.error().technicalDetail;
    // The first load also analysed the recording, which changes the stamp once; the next two are remembered.
    const auto again = loadGameFlow(*w.store, w.game, now);
    ASSERT_TRUE(again);
    EXPECT_EQ(again.value().windowText, one.value().windowText);
    EXPECT_NEAR(again.value().seconds, one.value().seconds, 1e-9);
    EXPECT_EQ(again.value().marks.size(), one.value().marks.size());
    w.record({}, 18000);
    const auto two = loadGameFlow(*w.store, w.game, now);
    ASSERT_TRUE(two);
    EXPECT_GT(two.value().seconds, one.value().seconds * 1.5);
}

TEST(EngineSection, TheNewestReadableLogIsUsedAndOnlyItsRecognizedValuesAreWorded) {
    World w;
    const auto older = w.record({}, 50);
    const auto newer = w.record({}, 50);
    {
        auto g = w.store->lock();
        const nlohmann::json ok{{"engine", "unreal"}, {"status", "ok"},
                                {"values", {{"engine_version", "5.3.2"}, {"graphics_api", "D3D12"}, {"shader_model", "SM6"}}},
                                {"counts", {{"shader_messages", 2}, {"load_errors", 0}}}, {"crash", false}};
        EXPECT_TRUE(facts::append(g.db(), older, "engine_log", ok).ok());
        EXPECT_TRUE(facts::append(g.db(), newer, "engine_log", {{"engine", "unreal"}, {"status", "not_written"}}).ok());
    }
    const auto section = application::engineSection(*w.store, w.game);
    ASSERT_TRUE(section);
    EXPECT_EQ(section.value().engine, "unreal");
    std::string all;
    for (const auto& line : section.value().lines) all += line.text + "\n";
    EXPECT_NE(all.find("engine version 5.3.2"), std::string::npos) << all;
    EXPECT_NE(all.find("D3D12 at SM6"), std::string::npos) << all;
    EXPECT_NE(all.find("2 messages"), std::string::npos) << all;
    EXPECT_EQ(all.find("error"), std::string::npos) << all;  // none were logged
}

TEST(EngineSection, AGameWithNoEngineFactsAndNoLogHasNothingToSay) {
    World w;
    const auto section = application::engineSection(*w.store, w.game);
    ASSERT_TRUE(section);
    EXPECT_TRUE(section.value().engine.empty());
    EXPECT_TRUE(section.value().lines.empty());
}

}  // namespace
