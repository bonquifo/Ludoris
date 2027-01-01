// Sensor statistics and the DiagnosticService over a SYNTHETIC session written to a temp store: persistence, evidence
// chain, idempotence, determinism and the empty-session counterexample. Nothing here is a measurement.
#include "analysis/compare/comparison_service.h"
#include "analysis/sensors/sensor_series.h"
#include "analysis/services/diagnostic_service.h"
#include "analysis/services/session_service.h"
#include "platform/uuid_gen.h"
#include "storage/repositories.h"
#include "support/temp_dir.h"

#include <gtest/gtest.h>

namespace ludoris::analysis {
namespace {

using namespace ludoris::storage;

TEST(SensorStats, MissingSamplesLowerCoverageAndNeverCountAsZero) {
    SensorChannel c;
    for (int i = 0; i < 10; ++i) {
        SensorPoint p{i * 1'000'000'000LL, (i + 1) * 1'000'000'000LL, std::nullopt};
        if (i != 3) p.value = 100.0 + 2.0 * i;
        c.points.push_back(p);
    }
    const auto s = channelStats(c, 0, 10'000'000'000LL);
    EXPECT_EQ(s.samples, 9);
    EXPECT_EQ(s.missing, 1);
    EXPECT_DOUBLE_EQ(*s.minimum, 100.0);
    EXPECT_DOUBLE_EQ(*s.peak, 118.0);
    EXPECT_DOUBLE_EQ(*s.delta, 18.0);
    EXPECT_NEAR(*s.slopePerSecond, 2.0, 1e-9);
    EXPECT_NEAR(s.coverage, 0.9, 1e-9);
    const auto none = channelStats(c, 3'000'000'000LL, 4'000'000'000LL);
    EXPECT_FALSE(none.p50);
    EXPECT_FALSE(channelSum(c, 3'000'000'000LL, 4'000'000'000LL));
}

class DiagnosticServiceTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto opened = Store::open(dir_.path() / "data");
        ASSERT_TRUE(opened.ok()) << opened.error().technicalDetail;
        store_ = std::move(opened).value();
        GameRow game;
        game.profile.id = newId<GameTag>();
        game.profile.displayName = "Synthetic";
        game.profile.createdUtc = game.profile.updatedUtc = UtcMicros(1);
        game.pathIdentity = std::string(64, 'a');
        auto g = store_->lock();
        const auto inserted = games::insert(g.db(), game);
        ASSERT_TRUE(inserted.ok()) << inserted.error().technicalDetail;
        gameId_ = game.profile.id;
    }

    // A completed session; `frames` app_frame intervals of 10 ms with the GPU busy 9.6 ms of each.
    SessionId session(int frames, CaptureState state = CaptureState::Completed, const TestConditions& conditions = {}) {
        auto g = store_->lock();
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = gameId_;
        s.state = state;
        to_json(s.conditions, conditions);
        s.adapterKey = "pci:0000:01:00.0";
        s.createdUtc = s.updatedUtc = UtcMicros(1);
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        const auto sid = sessions::sid(g.db(), s.id).value();
        if (frames == 0) return s.id;
        StreamRow stream;
        stream.id = newId<StreamTag>().toString();
        stream.swapchainKey = "0x1";
        stream.domain = FrameDomain::AppFrame;
        stream.attribution = {{"status", "verified"}, {"evidence", {{"selected_luid", "0x1"}}}};
        const auto streamSid = capture_rows::insertStream(g.db(), s.id, stream).value();
        for (int i = 0; i < frames; ++i) {
            FrameRow f;
            f.seq = i;
            f.elapsedNs = (i + 1) * 10'000'000LL;
            f.durationMs = 10.0;
            f.gpuBusyMs = 9.6;
            f.cpuBusyMs = 3.0;
            EXPECT_TRUE(capture_rows::insertFrame(g.db(), sid, streamSid, f).ok());
        }
        ChannelRow util{0, MetricScope::Device, "pci:0000:01:00.0", "gpu.pci_0000_01_00_0.utilization_percent", "percent", "nvml"};
        EXPECT_TRUE(capture_rows::insertChannel(g.db(), sid, util).ok());
        for (int i = 0; i < frames / 100; ++i) {
            SensorRow r;
            r.channelId = 0;
            r.seq = i;
            r.startNs = i * 1'000'000'000LL;
            r.endNs = r.startNs + 1'000'000'000LL;
            r.value = 99.0;
            r.status = MetricStatus::Ok;
            EXPECT_TRUE(capture_rows::insertSensor(g.db(), sid, r).ok());
        }
        return s.id;
    }

    static nlohmann::json rule(const nlohmann::json& findings, const std::string& id) {
        for (const auto& f : findings)
            if (f["ruleId"] == id) return f;
        ADD_FAILURE() << "no " << id;
        return {};
    }

    ::ludoris::testing::TempDir dir_{"diagsvc"};
    std::unique_ptr<Store> store_;
    GameId gameId_;
};

TEST_F(DiagnosticServiceTest, StoresFindingsWithAnEvidenceChainAndIsIdempotent) {
    const auto id = session(3000);
    DiagnosticService service(*store_);
    const auto first = service.analyze(id);
    ASSERT_TRUE(first.ok()) << first.error().technicalDetail;
    const auto second = service.analyze(id);
    ASSERT_TRUE(second.ok());
    EXPECT_EQ(first.value().dump(), second.value().dump());
    EXPECT_EQ(first.value()["sessionClass"], "gpu_limited");

    const auto findings = service.findings(id);
    ASSERT_TRUE(findings.ok());
    ASSERT_EQ(findings.value().size(), 16u) << "running again must replace, not add";
    const auto d01 = rule(findings.value(), "D01");
    EXPECT_EQ(d01["state"], "triggered");
    const auto explained = service.explain(d01["id"].get<std::string>());
    ASSERT_TRUE(explained.ok()) << explained.error().technicalDetail;
    ASSERT_FALSE(explained.value()["evidence"].empty());
    EXPECT_EQ(explained.value()["sessionId"], id.toString());
    EXPECT_EQ(explained.value()["evidence"][0]["method"].get<std::string>().rfind("ludoris.analysis:D01@", 0), 0u);

    const auto retests = service.retests(id);
    ASSERT_TRUE(retests.ok());
    EXPECT_FALSE(retests.value().empty());

    auto g = store_->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM summaries WHERE selector = 'session';").value(), 1);
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM summaries WHERE selector = 'model';").value(), 1);
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM findings;").value(), 16);
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM evidence e WHERE NOT EXISTS "
                               "(SELECT 1 FROM finding_evidence f WHERE f.evidence_id = e.id);").value(), 0);
    EXPECT_EQ(g.db().scalarText("SELECT printf('%.0f', json_extract(metrics_json, '$.avgFps')) FROM summaries WHERE selector = 'session';").value(), "100");
}

// A warmup or a segment reaching past the recording must not create windows for time that was never recorded.
TEST_F(DiagnosticServiceTest, TheModelIsStoredAndMadeForARecordingAnalysedBeforeItExisted) {
    const auto id = session(3000);
    DiagnosticService service(*store_);
    ASSERT_TRUE(service.analyze(id).ok());
    {
        auto g = store_->lock();
        const auto model = loadModel(g.db(), id);
        ASSERT_TRUE(model.ok()) << model.error().technicalDetail;
        ASSERT_TRUE(model.value());
        ASSERT_EQ(model.value()->stretches.size(), 6u);
        const auto& s = model.value()->stretches.front();
        EXPECT_DOUBLE_EQ(s.frameMs, 10.0);
        EXPECT_DOUBLE_EQ(*s.gpuMs, 9.6);
        EXPECT_DOUBLE_EQ(*s.cpuMs, 3.0);
        EXPECT_EQ(s.limit, Limit::Gpu);
        EXPECT_EQ(model.value()->frames, 3000);
        EXPECT_NEAR(model.value()->seconds, 30.0, 1e-9);
        EXPECT_TRUE(g.db().exec("DELETE FROM summaries WHERE selector = 'model';").ok());
    }
    ASSERT_TRUE(ensureAnalyzed(*store_, id).ok());
    auto g = store_->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM summaries WHERE selector = 'model';").value(), 1);
}

TEST_F(DiagnosticServiceTest, WarmupAndOverlongSegmentsStopAtTheEndOfTheRecording) {
    TestConditions warmup;
    warmup.warmupSeconds = 3;
    TestConditions segment;
    segment.selectedSegment = TimeSegment{3.0, 900000.0};
    DiagnosticService service(*store_);
    for (const auto& conditions : {warmup, segment}) {
        const auto result = service.analyze(session(3000, CaptureState::Completed, conditions));   // 30 s recording
        ASSERT_TRUE(result.ok()) << result.error().technicalDetail;
        const auto& windows = result.value()["windows"];
        ASSERT_FALSE(windows.empty());
        EXPECT_LE(windows.size(), 27u);
        EXPECT_LT(windows.back()["startNs"].get<std::int64_t>(), 30'000'000'000LL);
    }
}

// Counterexample: without frames (for example only static inspection) nothing is ever called a bottleneck.
TEST_F(DiagnosticServiceTest, ASessionWithoutFramesNeverYieldsABottleneck) {
    const auto id = session(0);
    const auto result = DiagnosticService(*store_).analyze(id);
    ASSERT_TRUE(result.ok()) << result.error().technicalDetail;
    EXPECT_EQ(result.value()["sessionClass"], "unavailable");
    for (const auto& f : result.value()["findings"]) EXPECT_NE(f["state"], "triggered") << f["ruleId"];
}

TEST_F(DiagnosticServiceTest, UnfinishedSessionsAndUnknownIdsAreRefused) {
    const auto id = session(10, CaptureState::Interrupted);
    DiagnosticService service(*store_);
    const auto refused = service.analyze(id);
    ASSERT_FALSE(refused.ok());
    EXPECT_EQ(refused.error().code, ErrorCode::InvalidState);
    EXPECT_FALSE(service.analyze(newId<SessionTag>()).ok());
    EXPECT_FALSE(service.explain("nope").ok());
}

TEST_F(DiagnosticServiceTest, TimelineNeverFillsGapsWithZeroAndDeleteRemovesEverything) {
    const auto id = session(3000);
    ASSERT_TRUE(DiagnosticService(*store_).analyze(id).ok());
    SessionService sessionsService(*store_);
    TimelineRequest request;
    request.buckets = 10;
    request.fromSeconds = 0;
    request.toSeconds = 60;   // twice the recording: the second half has no data
    const auto timeline = sessionsService.timeline(id, request);
    ASSERT_TRUE(timeline.ok()) << timeline.error().technicalDetail;
    const auto& last = timeline.value()["frames"]["app_frame"]["buckets"].back();
    EXPECT_TRUE(last["empty"].get<bool>());
    EXPECT_TRUE(last["mean"].is_null()) << last.dump();
    request.buckets = 0;
    EXPECT_FALSE(sessionsService.timeline(id, request).ok());

    ASSERT_TRUE(sessionsService.remove(id).ok());
    auto g = store_->lock();
    for (const char* table : {"sessions", "frame_intervals", "findings", "evidence", "summaries"})
        EXPECT_EQ(g.db().scalarInt(std::string("SELECT COUNT(*) FROM ") + table + ";").value(), 0) << table;
}

}  // namespace
}  // namespace ludoris::analysis
