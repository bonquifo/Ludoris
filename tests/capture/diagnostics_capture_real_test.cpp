// diagnostics_real (MASTER_PLAN B4): the self-owned test renderer is captured through the real providers in three known
// regimes (GPU bound, CPU bound, capped with injected stalls) and the stored session is analysed. Label capture_real;
// skips without ETW rights or an NVML-mapped NVIDIA adapter. Only the renderer is ever launched.
#include "../../src/analysis/crosscheck/crosscheck.h"
#include "../../src/analysis/services/diagnostic_service.h"
#include "../../src/capture/capture_service.h"
#include "../../src/capture/default_deps.h"
#include "../../src/capture/presentmon/presentmon_probe.h"
#include "../../src/platform/file_identity.h"
#include "../../src/platform/text.h"
#include "../renderer/tests/renderer_process.h"
#include "../support/temp_dir.h"
#include "presentmon/presentmon_test_support.h"

#include <gtest/gtest.h>

#include <fstream>
#include <iostream>

namespace {

using namespace ludoris;
using namespace ludoris::capture;
using namespace ludoris::storage;

class DiagnosticsRealTest : public ::testing::Test {
protected:
    void SetUp() override {
        environment_ = ludoris::capture::testing::pinnedPresentMonConfig();
        ASSERT_FALSE(environment_.presentMonPath.empty());
        const auto probe = presentmon::probePresentMon(environment_);
        if (!probe.canStartSession) GTEST_SKIP() << "frames.presentmon is " << toString(probe.status) << ": " << probe.canStartReason;
        hardware_ = std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders(environment_));
        auto adapters = hardware_->listAdapters();
        ASSERT_TRUE(adapters.ok()) << adapters.error().technicalDetail;
        for (const auto& g : adapters.value())
            if (g.isNvidia && !g.isSoftware && g.nvmlIndex) nvidia_ = g;
        if (!nvidia_) GTEST_SKIP() << "no NVIDIA adapter mapped to NVML on this machine";
    }

    // Launches the renderer with `args`, records `seconds` of it and returns the session id.
    std::optional<SessionId> record(std::vector<std::string> args, int seconds) {
        const auto exe = ::ludoris::testing::rendererExePath();
        auto opened = Store::open(dir_.path() / "data");
        if (!opened) { ADD_FAILURE() << opened.error().technicalDetail; return std::nullopt; }
        store_ = std::move(opened).value();
        GameId game;
        {
            GameRow r;
            r.profile.id = game = newId<GameTag>();
            r.profile.displayName = "Diagnostics renderer";
            r.profile.selectedPath = pathToUtf8(exe);
            auto identity = queryFileIdentity(exe);
            if (!identity) { ADD_FAILURE() << "no identity for the renderer"; return std::nullopt; }
            r.profile.selectedFileId = identity.value().idString();
            r.profile.rememberPath = true;
            r.profile.availability = Availability::Available;
            r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
            r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
            auto g = store_->lock();
            if (!games::insert(g.db(), r).ok()) { ADD_FAILURE() << "game insert failed"; return std::nullopt; }
        }
        std::string error;
        args.insert(args.end(), {"--duration-s", std::to_string(seconds + 20), "--adapter-vendor", "nvidia",
                                 "--ground-truth", pathToUtf8(truthPath())});
        if (!renderer_.start(args, &error)) { ADD_FAILURE() << error; return std::nullopt; }
        if (!renderer_.waitStartupJson()) { ADD_FAILURE() << renderer_.stderrText(); return std::nullopt; }

        SystemDepsOptions options;
        options.environment = environment_;
        options.detailedTraceProviders = false;
        CaptureService svc(makeSystemCaptureDeps(*store_, hardware_, options));
        CaptureRequest request;
        request.gameId = game;
        request.adapterId = nvidia_->adapterKey;
        request.attachPid = renderer_.pid();
        request.armTimeoutSeconds = 30;
        request.recordLimitSeconds = seconds;
        request.retainRaw = true;      // kept so the stored frames can be cross-checked against PresentMon's own rows
        auto armed = svc.arm(request);
        if (!armed) { ADD_FAILURE() << armed.error().userMessage << " | " << armed.error().technicalDetail; return std::nullopt; }
        auto waited = svc.wait();
        if (!waited) { ADD_FAILURE() << waited.error().technicalDetail; return std::nullopt; }
        renderer_.postToWindow(WM_CLOSE, 0);
        renderer_.waitExit(std::chrono::seconds(15));
        if (waited.value().state != CaptureState::Completed) { ADD_FAILURE() << "capture did not complete"; return std::nullopt; }
        return armed.value();
    }

    std::filesystem::path truthPath() const { return dir_.path() / L"truth.csv"; }

    // Analyses twice (a reopened store the second time) and checks that the findings are byte-identical.
    nlohmann::json analyse(const SessionId& id) {
        auto first = analysis::DiagnosticService(*store_).analyze(id);
        if (!first) { ADD_FAILURE() << first.error().userMessage << " | " << first.error().technicalDetail; return {}; }
        store_.reset();
        auto reopened = Store::open(dir_.path() / "data");
        if (!reopened) { ADD_FAILURE() << reopened.error().technicalDetail; return {}; }
        store_ = std::move(reopened).value();
        auto second = analysis::DiagnosticService(*store_).analyze(id);
        if (!second) { ADD_FAILURE() << second.error().technicalDetail; return {}; }
        EXPECT_EQ(first.value().dump(), second.value().dump()) << "re-analysis is not deterministic";
        print(first.value());
        return first.value();
    }

    static void print(const nlohmann::json& d) {
        std::cout << "[observed] sessionClass=" << d["sessionClass"] << " domain=" << d["primaryDomain"] << "\n";
        for (const auto& f : d["findings"])
            std::cout << "[observed]   " << f["ruleId"] << " " << f["state"] << " " << f["classification"] << " " << f["confidence"] << "\n";
    }

    static nlohmann::json finding(const nlohmann::json& d, const std::string& rule) {
        for (const auto& f : d["findings"])
            if (f["ruleId"] == rule) return f;
        ADD_FAILURE() << "no finding " << rule;
        return {};
    }

    ::ludoris::testing::TempDir dir_{"diag"};
    ::ludoris::testing::RendererProcess renderer_;
    decltype(ludoris::capture::testing::pinnedPresentMonConfig()) environment_;
    std::shared_ptr<inventory::HardwareService> hardware_;
    std::optional<GpuInfo> nvidia_;
    std::unique_ptr<Store> store_;
};

TEST_F(DiagnosticsRealTest, GpuBoundRunIsReportedAsGpuLimited) {
    const auto id = record({"--gpu-load", "150000"}, 22);
    ASSERT_TRUE(id);
    const auto d = analyse(*id);
    ASSERT_FALSE(d.empty());
    EXPECT_EQ(finding(d, "D01")["classification"], "gpu_limited");
    EXPECT_NE(finding(d, "D02")["state"], "triggered");
    EXPECT_EQ(d["sessionClass"], "gpu_limited");
}

TEST_F(DiagnosticsRealTest, CpuBoundRunIsReportedAsCpuSide) {
    const auto id = record({"--cpu-work-ms", "23"}, 22);
    ASSERT_TRUE(id);
    const auto d = analyse(*id);
    ASSERT_FALSE(d.empty());
    EXPECT_EQ(finding(d, "D02")["classification"], "cpu_side");
    EXPECT_NE(finding(d, "D01")["state"], "triggered");
    EXPECT_EQ(d["sessionClass"], "cpu_side");
}

TEST_F(DiagnosticsRealTest, CappedRunWithStallsShowsTheCapAndTheHitchesAtTheirTrueTimes) {
    const auto id = record({"--cap-fps", "60", "--hitch", "10:120,16:300"}, 24);
    ASSERT_TRUE(id);
    const auto d = analyse(*id);
    ASSERT_FALSE(d.empty());
    EXPECT_EQ(finding(d, "D11")["state"], "triggered");
    EXPECT_NE(finding(d, "D01")["state"], "triggered") << "a capped run is never GPU limited";
    EXPECT_NE(finding(d, "D02")["state"], "triggered") << "a capped run is never CPU-side";
    EXPECT_EQ(d["sessionClass"], "capped");

    // Metrics of the stored session against the same run's raw PresentMon CSV, parsed by the independent external-log reader.
    {
        std::ifstream raw;
        {
            auto g = store_->lock();
            auto rows = artifacts::forSession(g.db(), *id);
            ASSERT_TRUE(rows.ok());
            for (const auto& a : rows.value())
                if (a.kind == ArtifactKind::RawCsv) raw.open(store_->root().root() / pathFromUtf8(a.relpath), std::ios::binary);
        }
        ASSERT_TRUE(raw.is_open()) << "the raw PresentMon CSV was not retained";
        auto log = analysis::external::parseExternalFrameLog(raw);
        ASSERT_TRUE(log.ok()) << log.error().technicalDetail;
        auto g = store_->lock();
        auto check = analysis::crosscheck::crosscheckSession(g.db(), *id, log.value());
        ASSERT_TRUE(check.ok()) << check.error().technicalDetail;
        ASSERT_FALSE(check.value().domains.empty());
        for (const auto& c : check.value().domains) {
            EXPECT_EQ(c.verdict, "agree") << toString(c.domain) << " " << nlohmann::json(c).dump();
            EXPECT_TRUE(c.sameWindowLikely) << toString(c.domain);
        }
    }

    // Every injected stall whose frame was stored appears as a hitch event: the hitch's peak frame starts and ends within one
    // frame period of the ground-truth stall.
    std::vector<std::pair<std::int64_t, double>> truth;   // (qpc before present, stall ms)
    std::ifstream in(truthPath());
    std::string line;
    while (std::getline(in, line)) {
        const auto marker = line.find("hitch:");
        if (marker == std::string::npos) continue;
        const auto a = line.find(',');
        truth.emplace_back(std::stoll(line.substr(a + 1)), std::stod(line.substr(marker + 6)));
    }
    ASSERT_FALSE(truth.empty());
    const auto& events = d["hitches"]["app_present"]["events"];
    const std::int64_t freq = ::ludoris::testing::qpcFreqTicks();
    int found = 0;
    for (const auto& [qpc, ms] : truth) {
        auto g = store_->lock();
        auto st = g.db().prepare("SELECT f.seq, f.qpc_ticks FROM frame_intervals f JOIN session_streams s ON s.sid = f.stream_sid "
                                 "WHERE s.session_id = ? AND s.domain = 'app_present' ORDER BY ABS(f.qpc_ticks - ?) LIMIT 1;");
        ASSERT_TRUE(st.ok());
        st.value().bind(1, id->toString()).bind(2, qpc);
        auto step = st.value().step();
        ASSERT_TRUE(step.ok() && step.value());
        const double offMs = std::abs(static_cast<double>(st.value().i64(1) - qpc)) * 1000.0 / static_cast<double>(freq);
        if (offMs > 2.0) continue;   // the stall fell outside the recorded window
        const std::int64_t seq = st.value().i64(0);
        bool matched = false;
        for (const auto& e : events)
            if (std::llabs(e["peak_seq"].get<std::int64_t>() - seq) <= 1) matched = true;
        EXPECT_TRUE(matched) << "no hitch event for the " << ms << " ms stall at stored frame " << seq;
        ++found;
    }
    EXPECT_GE(found, 1) << "no injected stall fell inside the recording";
}

}  // namespace
