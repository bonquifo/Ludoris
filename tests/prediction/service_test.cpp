// Comparison, prediction, reference interchange and export over SYNTHETIC sessions in temp stores. Nothing is measured.
#include "analysis/compare/comparison_service.h"
#include "analysis/predict/prediction_service.h"
#include "analysis/report/reference.h"
#include "analysis/report/report_service.h"
#include "analysis/services/diagnostic_service.h"
#include "analysis/services/session_service.h"
#include "platform/text.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

namespace ludoris::analysis {
namespace {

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
    SessionId record(double ms, const TestConditions& c, double gpuShare = 0.5, int frames = 3000) {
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
        for (int i = 0; i < frames; ++i) {
            FrameRow f;
            f.seq = i;
            f.elapsedNs = static_cast<std::int64_t>((i + 1) * ms * 1e6);
            f.durationMs = ms;
            f.gpuBusyMs = ms * gpuShare;
            f.cpuBusyMs = ms * 0.3;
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

nlohmann::json deltaOf(const nlohmann::json& comparison, const std::string& metric) {
    for (const auto& d : comparison["deltas"])
        if (d["metric"] == metric) return d;
    ADD_FAILURE() << "no delta " << metric;
    return {};
}

std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

RedactionContext redaction(bool includePaths = false) {
    RedactionContext r;
    r.includePaths = includePaths;
    return r;
}

TEST(Comparison, OneChangeGivesDeltasAndARetestReadingButNoCausalClaim) {
    World w("cmp");
    const auto a = w.record(10.0, conditions(1.0), 0.96);
    const auto b = w.record(8.0, conditions(0.5), 0.96);
    ASSERT_TRUE(DiagnosticService(*w.store).analyze(a).ok());
    ComparisonService service(*w.store);
    const auto r = service.compare(a, b);
    ASSERT_TRUE(r.ok()) << r.error().technicalDetail;
    const auto& c = r.value();
    EXPECT_EQ(c["oneChange"], "render_scale");
    EXPECT_EQ(c["conditionsComparable"], false);
    EXPECT_NEAR(deltaOf(c, "avg_fps")["percent"].get<double>(), 25.0, 1e-6);
    EXPECT_TRUE(deltaOf(c, "hitch_count")["percent"].is_null());
    EXPECT_FALSE(deltaOf(c, "hitch_count")["note"].get<std::string>().empty());
    ASSERT_EQ(c["retestAssessment"].size(), 1u) << c.dump(1);
    EXPECT_EQ(c["retestAssessment"][0]["verdict"], "supports");
    EXPECT_EQ(c["retestAssessment"][0]["confidence"], "likely");
    EXPECT_NE(c["caveats"].dump().find("does not prove"), std::string::npos);
    ASSERT_TRUE(service.compare(a, b).ok());
    EXPECT_EQ(w.count("SELECT COUNT(*) FROM comparison_runs;"), 1);
}

TEST(Comparison, SeveralChangesAttributeNoCauseAndReferencesListOnlyComparableRuns) {
    World w("cmp2");
    const auto a = w.record(10.0, conditions(1.0));
    const auto same = w.record(10.1, conditions(1.0));
    const auto one = w.record(8.0, conditions(0.5));
    auto two = conditions(0.5);
    two.qualityPreset = {"Low", ValueSource::Manual};
    const auto many = w.record(6.0, two);
    ComparisonService service(*w.store);
    const auto r = service.compare(a, many);
    ASSERT_TRUE(r.ok()) << r.error().technicalDetail;
    EXPECT_TRUE(r.value()["oneChange"].is_null());
    EXPECT_NE(r.value()["caveats"].dump().find("no cause"), std::string::npos);
    ASSERT_TRUE(service.compare(a, same).ok() && service.compare(a, one).ok());
    const auto refs = service.listEligibleReferences(a);
    ASSERT_TRUE(refs.ok());
    ASSERT_EQ(refs.value()["items"].size(), 2u) << refs.value().dump(1);
    const auto plan = service.retestPlan(a);
    ASSERT_TRUE(plan.ok());
    EXPECT_EQ(plan.value()["keepTheSame"]["route"], "bench");
    EXPECT_TRUE(plan.value()["stateBeforeRetesting"].empty()) << plan.value().dump(1);
}

TEST(Prediction, ColdStartThenARangeThatReproducesFromItsStoredSources) {
    World w("predict");
    predict::PredictionService service(*w.store);
    const nlohmann::json config = {{"game", w.game}};
    const auto cold = service.estimate(config, conditions());
    ASSERT_TRUE(cold.ok()) << cold.error().technicalDetail;
    EXPECT_EQ(cold.value()["status"], "insufficient_evidence");
    ASSERT_TRUE(service.reproduce(cold.value()["id"]).value()["reproduced"].get<bool>());

    for (const double ms : {10.0, 10.2, 9.8}) w.record(ms, conditions());
    const auto range = service.estimate(config, conditions(), 90.0);
    ASSERT_TRUE(range.ok()) << range.error().technicalDetail;
    EXPECT_EQ(range.value()["status"], "measured_reference") << range.value().dump(1);
    EXPECT_EQ(range.value()["method"], "matched_range");
    EXPECT_EQ(range.value()["independentRuns"], 3);
    EXPECT_EQ(range.value()["avgFps"]["meetsTarget"], "meets_historically");
    const std::string id = range.value()["id"];
    const auto again = service.reproduce(id);
    ASSERT_TRUE(again.ok()) << again.error().technicalDetail;
    EXPECT_TRUE(again.value()["reproduced"].get<bool>()) << again.value().dump(1);
    EXPECT_EQ(w.count("SELECT COUNT(*) FROM estimate_sources WHERE role = 'matched_run';"), 3);
    // Deleting a source run removes the estimate that rested on it.
    const auto source = SessionId::parse(range.value()["sources"][0]["sessionId"].get<std::string>());
    ASSERT_TRUE(SessionService(*w.store).remove(*source).ok());
    EXPECT_FALSE(service.get(id).ok());
}

TEST(Reference, RoundTripsAsImportedUnverifiedAndIsNeverShownAsALocalResult) {
    World origin("ref-origin");
    World other("ref-other");
    const auto id = origin.record(10.0, conditions());
    const auto record = buildReference(*origin.store, id, redaction());
    ASSERT_TRUE(record.ok()) << record.error().technicalDetail;
    const auto file = origin.dir.path() / "record.json";
    std::ofstream(file, std::ios::binary) << record.value().dump(2);

    EXPECT_EQ(importReference(*origin.store, file).error().code, ErrorCode::AlreadyExists);
    const auto imported = importReference(*other.store, file);
    ASSERT_TRUE(imported.ok()) << imported.error().technicalDetail;
    EXPECT_EQ(imported.value().session, id);
    EXPECT_EQ(imported.value().game, other.game) << "the same build fingerprint attaches it to the local profile";
    EXPECT_FALSE(imported.value().gameCreated);
    EXPECT_EQ(importReference(*other.store, file).error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(other.count("SELECT COUNT(*) FROM import_provenance WHERE authenticity = 'unverified';"), 1);

    RunDescriptor there, here;
    {
        auto g = other.store->lock();
        there = loadRunDescriptor(g.db(), id).value();
    }
    {
        auto g = origin.store->lock();
        here = loadRunDescriptor(g.db(), id).value();
    }
    EXPECT_TRUE(there.imported);
    EXPECT_EQ(there.fields, here.fields);
    EXPECT_EQ(nlohmann::json(there.metrics.at(FrameDomain::AppFrame)), nlohmann::json(here.metrics.at(FrameDomain::AppFrame)));
    EXPECT_FALSE(DiagnosticService(*other.store).analyze(id).ok()) << "an imported record has no frames to analyse";
    GameListQuery q;
    {
        auto g = other.store->lock();
        const auto page = games::list(g.db(), q);
        ASSERT_TRUE(page.ok());
        ASSERT_EQ(page.value().items.size(), 1u);
        EXPECT_FALSE(page.value().items[0].avgFps);
        EXPECT_EQ(page.value().items[0].reportCount, 0);
    }
}

TEST(Reference, InvalidRecordsAreRejectedWithoutWritingAnything) {
    World origin("bad-origin");
    World other("bad-other");
    const auto id = origin.record(10.0, conditions());
    const auto record = buildReference(*origin.store, id, redaction()).value();
    const auto rejects = [&](nlohmann::json doc, const std::string& why) {
        const auto file = origin.dir.path() / "bad.json";
        std::ofstream(file, std::ios::binary | std::ios::trunc) << doc.dump();
        EXPECT_FALSE(importReference(*other.store, file).ok()) << why;
    };
    auto doc = record;
    doc["schema"] = "ludoris.reference/9.0";
    rejects(doc, "unknown schema");
    doc = record;
    doc["sourceSessionId"] = "not-an-id";
    rejects(doc, "bad id");
    doc = record;
    doc["metrics"]["app_frame"]["avgFps"] = -5;
    rejects(doc, "negative frame rate");
    doc = record;
    doc["metrics"]["app_frame"]["p99Ms"] = 1.0;
    rejects(doc, "percentiles out of order");
    doc = record;
    doc["fields"]["run_this"] = "x";
    rejects(doc, "unknown field");
    doc = record;
    doc["conditions"]["width"] = {{"value", 999999}, {"source", "manual"}};
    rejects(doc, "resolution out of range");
    doc = record;
    doc["algorithm"]["metrics"] = "metrics/0.1";
    rejects(doc, "other metrics version");
    EXPECT_EQ(other.count("SELECT COUNT(*) FROM sessions;"), 0);
    EXPECT_EQ(other.count("SELECT COUNT(*) FROM games;"), 1);
}

TEST(Export, ReportsAreRedactedEscapedAndNeverOverwriteOrEnterTheGameFolder) {
    ::ludoris::testing::TempDir gameDir("gamedir");
    World w("export", "<script>alert(1)</script>", pathToUtf8(gameDir.path() / "game.exe"));
    const auto id = w.record(10.0, conditions(1.0, "saved in C:\\Users\\someone\\saves\\slot1.sav"));
    ASSERT_TRUE(DiagnosticService(*w.store).analyze(id).ok());
    ReportService reports(*w.store, redaction());

    const auto json = w.dir.path() / "report.json";
    ASSERT_TRUE(reports.exportSession(id, ExportFormat::Json, json).ok());
    const std::string text = slurp(json);
    EXPECT_EQ(text.find("someone"), std::string::npos);
    EXPECT_NE(text.find("slot1.sav"), std::string::npos);
    EXPECT_EQ(nlohmann::json::parse(text)["schema"], "ludoris.report/1.0");
    EXPECT_EQ(reports.exportSession(id, ExportFormat::Json, json).error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(reports.exportSession(id, ExportFormat::Json, gameDir.path() / "x.json").error().code, ErrorCode::PathUnsafe);

    const auto html = w.dir.path() / "report.html";
    ASSERT_TRUE(reports.exportSession(id, ExportFormat::Html, html).ok());
    const std::string page = slurp(html);
    EXPECT_EQ(page.find("<script"), std::string::npos);
    EXPECT_NE(page.find("&lt;script&gt;"), std::string::npos);
    EXPECT_NE(page.find("<svg"), std::string::npos);

    const auto csv = w.dir.path() / "frames.csv";
    const auto written = reports.exportSession(id, ExportFormat::Csv, csv);
    ASSERT_TRUE(written.ok()) << written.error().technicalDetail;
    ASSERT_EQ(written.value().files.size(), 2u);
    const std::string frames = slurp(csv);
    EXPECT_EQ(std::count(frames.begin(), frames.end(), '\n'), 3001);
    EXPECT_NE(slurp(written.value().files[1]).find("utilization_percent"), std::string::npos);

    const auto kept = w.dir.path() / "kept.json";
    ASSERT_TRUE(ReportService(*w.store, redaction(true)).exportSession(id, ExportFormat::Json, kept).ok());
    EXPECT_NE(slurp(kept).find("someone"), std::string::npos);

    // A session report can be imported: its reference record is inside.
    World other("export-import");
    const auto imported = importReference(*other.store, json);
    ASSERT_TRUE(imported.ok()) << imported.error().technicalDetail;
}

}  // namespace
}  // namespace ludoris::analysis
