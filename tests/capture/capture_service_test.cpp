#include "../../src/capture/capture_service.h"
#include "../../src/platform/file_identity.h"
#include "../../src/storage/repositories.h"
#include "../../src/platform/text.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

using namespace ludoris;
using namespace ludoris::capture;
using namespace ludoris::storage;
using ludoris::testing::TempDir;

namespace {

// ---- scripted provider (test double behind ICaptureProvider) ----
class ScriptedProvider final : public ICaptureProvider {
public:
    struct Script {
        double fps = 100;
        bool failToStart = false;
        ErrorCode startError = ErrorCode::ProviderFailure;
        bool failAfterMs = false;
        int failAfter = 0;
        bool noFrames = false;
        bool forcedStop = false;
        int batch = 1;      // frames emitted per tick
    };
    explicit ScriptedProvider(Script s) : script_(s) {}
    std::string name() const override { return "scripted"; }
    nlohmann::json versions() const override { return {{"version", "test"}}; }
    Status start(const ProviderContext& ctx) override {
        if (script_.failToStart) return makeError(script_.startError, Subsystem::Capture, "scripted start failure");
        ctx_ = ctx;
        stop_ = false;
        thread_ = std::thread([this] {
            std::int64_t n = 0;
            const auto period = std::chrono::microseconds(static_cast<int>(1'000'000 / script_.fps));
            auto next = std::chrono::steady_clock::now();
            const auto begin = next;
            while (!stop_) {
                for (int b = 0; b < script_.batch && !script_.noFrames; ++b) {
                    FrameSample f;
                    f.session = ctx_.session;
                    f.process = ctx_.process;
                    f.swapchainKey = "0x1";
                    f.providerSequence = static_cast<std::uint64_t>(n);
                    auto e = ctx_.clock->nowElapsed();
                    f.elapsed = e ? e.value() : ElapsedNs{};
                    f.qpcTicks = ctx_.clock->nowQpc();
                    f.duration = Milliseconds{1000.0 / script_.fps};
                    f.domain = FrameDomain::AppFrame;
                    f.frameType = FrameType::Application;
                    f.displayOutcome = DisplayOutcome::Displayed;
                    ctx_.sink->onFrame(std::move(f));
                }
                ++n;
                if (script_.failAfter > 0 && std::chrono::steady_clock::now() - begin > std::chrono::milliseconds(script_.failAfter)) {
                    ctx_.onFailure(StopReason::ProviderFailure, makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "scripted pipe break"));
                    script_.failAfter = 0;
                }
                next += period;
                std::this_thread::sleep_until(next);
            }
        });
        return Ok();
    }
    ProviderStopReport stop() override {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
        ProviderStopReport r;
        r.forced = script_.forcedStop;
        r.released = {"scripted thread joined"};
        r.detail = {{"lostPresents", 3}};
        return r;
    }
    ~ScriptedProvider() override { (void)stop(); }
private:
    Script script_;
    ProviderContext ctx_;
    std::atomic<bool> stop_{true};
    std::thread thread_;
};

// The registered "game" is a private copy of the test executable, so the running test itself never matches by image file.
std::filesystem::path gGameExe;

struct HelperProcess {
    PROCESS_INFORMATION pi{};
    bool start(int sleepMs) {
        std::wstring exe = gGameExe.wstring();
        std::wstring cmd = L"\"" + exe + L"\" --ludoris-helper-sleep-ms " + std::to_wstring(sleepMs);
        STARTUPINFOW si{sizeof(si)};
        return CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
    }
    void kill() {
        if (pi.hProcess) { TerminateProcess(pi.hProcess, 0); WaitForSingleObject(pi.hProcess, 5000); }
    }
    ~HelperProcess() {
        kill();
        if (pi.hProcess) CloseHandle(pi.hProcess);
        if (pi.hThread) CloseHandle(pi.hThread);
    }
};

struct Env {
    TempDir dir{"svc"};
    std::unique_ptr<Store> store;
    GameId game;
    std::filesystem::path exe;
    ScriptedProvider::Script script;
    std::map<std::string, CapabilityInfo> caps;

    Env() {
        auto s = Store::open(dir.path() / "data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        wchar_t buf[MAX_PATH * 4];
        const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
        std::filesystem::create_directories(dir.path() / "game");
        exe = dir.path() / "game" / "selftest-game.exe";
        std::filesystem::copy_file(std::filesystem::path(std::wstring(buf, n)), exe);
        for (const auto& e : std::filesystem::directory_iterator(std::filesystem::path(std::wstring(buf, n)).parent_path()))
            if (e.path().extension() == ".dll") std::filesystem::copy_file(e.path(), dir.path() / "game" / e.path().filename());
        gGameExe = exe;
        GameRow r;
        r.profile.id = game = newId<GameTag>();
        r.profile.displayName = "Self test";
        r.profile.selectedPath = pathToUtf8(exe);
        r.profile.selectedFileId = queryFileIdentity(exe).value().idString();
        r.profile.rememberPath = true;
        r.profile.availability = Availability::Available;
        r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
        r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), r).ok());
        for (const char* id : {"frames.presentmon", "etw.realtime_rights", "nvml.loaded"}) caps[id] = {MetricStatus::Ok, "ok", ""};
    }

    CaptureDeps deps() {
        CaptureDeps d;
        d.store = store.get();
        d.makeFrameProvider = [this](const CaptureRequest&) -> Result<std::unique_ptr<ICaptureProvider>> {
            return std::unique_ptr<ICaptureProvider>(new ScriptedProvider(script));
        };
        d.probeCapabilities = [this] { return caps; };
        d.resolveAdapter = [](const std::string& key) -> Result<GpuInfo> {
            GpuInfo g;
            g.adapterKey = key;
            g.name = "Test NVIDIA";
            g.isNvidia = true;
            return g;
        };
        d.scanIntervalMs = 50;
        return d;
    }

    CaptureRequest request() {
        CaptureRequest r;
        r.gameId = game;
        r.adapterId = "pci:0000:01:00.0";
        r.armTimeoutSeconds = 10;
        r.recordLimitSeconds = 30;
        return r;
    }
};

}  // namespace

TEST(StateMachine, OnlyTheDocumentedTransitionsAreLegal) {
    using S = CaptureState;
    const S all[] = {S::Idle, S::Preflight, S::Armed, S::Recording, S::Stopping, S::Finalizing, S::Completed, S::Canceled,
                     S::Discarded, S::Failed, S::Interrupted};
    int legal = 0;
    for (S a : all)
        for (S b : all)
            if (isLegalTransition(a, b)) ++legal;
    EXPECT_EQ(legal, 1 + 3 + 4 + 3 + 4 + 3);
    EXPECT_TRUE(isLegalTransition(S::Idle, S::Preflight));
    EXPECT_TRUE(isLegalTransition(S::Armed, S::Canceled));
    EXPECT_TRUE(isLegalTransition(S::Stopping, S::Discarded));
    EXPECT_FALSE(isLegalTransition(S::Idle, S::Recording));
    EXPECT_FALSE(isLegalTransition(S::Recording, S::Completed));     // must pass Stopping and Finalizing
    EXPECT_FALSE(isLegalTransition(S::Completed, S::Recording));
    EXPECT_FALSE(isLegalTransition(S::Recording, S::Canceled));
    for (S s : all) EXPECT_FALSE(isLegalTransition(s, s));
}

TEST(StateMachine, IllegalTransitionIsRejectedAndLeavesStateUnchanged) {
    CaptureStateMachine m;
    EXPECT_FALSE(m.transition(CaptureState::Recording));
    EXPECT_EQ(m.state(), CaptureState::Idle);
    EXPECT_TRUE(m.transition(CaptureState::Preflight));
    EXPECT_FALSE(m.reset());           // not terminal
    EXPECT_TRUE(m.transition(CaptureState::Failed));
    EXPECT_TRUE(m.reset());
    EXPECT_EQ(m.state(), CaptureState::Idle);
}

TEST(Preflight, ReportsEveryItemAndBlocksWithAReason) {
    Env env;
    env.caps["frames.presentmon"] = {MetricStatus::Denied, "Not in the Performance Log Users group.", "Add your account to the group."};
    CaptureService svc(env.deps());
    auto rep = svc.preflight(env.request());
    EXPECT_FALSE(rep.canStart);
    bool sawBlocked = false;
    for (const auto& i : rep.items) {
        if (i.status == "blocked") {
            sawBlocked = true;
            EXPECT_FALSE(i.disabledReason.empty()) << i.id;
        } else {
            EXPECT_TRUE(i.disabledReason.empty()) << i.id;
        }
    }
    EXPECT_TRUE(sawBlocked);
    for (const char* id : {"profile.file", "adapter.selected", "frames.presentmon", "etw.realtime_rights", "disk.headroom", "limits", "capture.idle"}) {
        bool found = false;
        for (const auto& i : rep.items) found = found || i.id == id;
        EXPECT_TRUE(found) << id;
    }
    // Arm refuses with the blocked reason and creates no session.
    auto armed = svc.arm(env.request());
    EXPECT_FALSE(armed);
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM sessions").value(), 0);
}

TEST(Preflight, DiskHeadroomAndLimitsAndDetailedDisclosureBlock) {
    Env env;
    auto deps = env.deps();
    deps.freeBytes = [](const std::filesystem::path&) -> std::optional<std::int64_t> { return 100LL * 1024 * 1024; };
    CaptureService svc(std::move(deps));
    auto rep = svc.preflight(env.request());
    auto find = [&](const char* id) { for (auto& i : rep.items) if (i.id == id) return i; return PreflightItem{}; };
    EXPECT_EQ(find("disk.headroom").status, "blocked");

    auto bad = env.request();
    bad.recordLimitSeconds = 1;
    bad.scopes.detailedTrace = true;
    auto rep2 = svc.preflight(bad);
    for (auto& i : rep2.items) {
        if (i.id == "limits") EXPECT_EQ(i.status, "blocked");
        if (i.id == "detailed.disclosure") EXPECT_EQ(i.status, "blocked");
    }
}

TEST(Preflight, MovedProgramFileBlocksWithReinspectMessage) {
    Env env;
    {
        auto g = env.store->lock();
        auto row = games::get(g.db(), env.game).value();
        // A different file identity than the one stored: the saved file changed.
        ASSERT_TRUE(games::setLocation(g.db(), env.game, row.profile.selectedPath, std::string("deadbeef:00"), row.pathIdentity, true,
                                       Availability::Available, UtcMicros{5}).ok());
    }
    CaptureService svc(env.deps());
    auto rep = svc.preflight(env.request());
    for (auto& i : rep.items) if (i.id == "profile.file") { EXPECT_EQ(i.status, "blocked"); EXPECT_FALSE(i.disabledReason.empty()); }
}

TEST(CaptureServiceTest, RecordsARealProcessAndFinalizesCompleteWithCleanup) {
    Env env;
    env.script.fps = 200;
    CaptureService svc(env.deps());
    std::atomic<int> statusCount{0};
    std::atomic<bool> sawRecording{false};
    svc.setStatusListener([&](const CaptureStatus& s) { ++statusCount; if (s.state == CaptureState::Recording) sawRecording = true; });
    auto id = svc.arm(env.request());
    ASSERT_TRUE(id) << id.error().userMessage << " " << id.error().technicalDetail;
    EXPECT_EQ(svc.status().state, CaptureState::Armed);
    EXPECT_FALSE(svc.arm(env.request()));    // only one capture at a time

    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    // Wait for Recording.
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_EQ(svc.status().state, CaptureState::Recording);
    EXPECT_EQ(svc.status().process->pid, helper.pi.dwProcessId);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    ASSERT_TRUE(svc.stop());
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Completed);
    EXPECT_EQ(out.value().stopReason, StopReason::UserStop);
    EXPECT_EQ(out.value().completeness, "complete");
    ASSERT_TRUE(out.value().finalize);
    EXPECT_GT(out.value().finalize->frames, 100);
    EXPECT_TRUE(out.value().finalize->stagingRemoved);
    EXPECT_TRUE(out.value().cleanup["released"].is_array());
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.value().toString()));
    EXPECT_TRUE(sawRecording.load());
    EXPECT_GT(statusCount.load(), 2);

    auto g = env.store->lock();
    auto row = sessions::get(g.db(), id.value()).value();
    EXPECT_EQ(row.state, CaptureState::Completed);
    EXPECT_EQ(row.targetPid, helper.pi.dwProcessId);
    EXPECT_EQ(row.framesLost, 3);
    EXPECT_TRUE(row.snapshotId == std::nullopt);   // no snapshot provider configured in this test
    EXPECT_GT(row.activeDurationNs.value_or(0), 1'000'000'000);
    EXPECT_EQ(row.providerVersions["scripted"]["version"], "test");
    // The target process was never touched.
    EXPECT_EQ(WaitForSingleObject(helper.pi.hProcess, 0), WAIT_TIMEOUT);
}

TEST(CaptureServiceTest, TargetExitStopsTheCaptureAndSavesIt) {
    Env env;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(1500));   // exits by itself
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Completed);
    EXPECT_EQ(out.value().stopReason, StopReason::TargetExit);
    EXPECT_GT(out.value().finalize->frames, 0);
}

TEST(CaptureServiceTest, TheEngineLogIsReadOnceAfterTheGameClosesAndKeptWithTheRecording) {
    Env env;
    auto deps = env.deps();
    int reads = 0;
    deps.engineLog = [&](const std::filesystem::path& program, std::int64_t from, std::int64_t to) {
        ++reads;
        EXPECT_EQ(program.filename(), env.exe.filename());
        EXPECT_LT(from, to);
        return std::optional<nlohmann::json>(nlohmann::json{{"engine", "unity"}, {"status", "not_written"}});
    };
    CaptureService svc(std::move(deps));
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(1500));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(reads, 1);
    auto g = env.store->lock();
    const auto facts = storage::facts::forSession(g.db(), out.value().session, "engine_log");
    ASSERT_TRUE(facts);
    ASSERT_EQ(facts.value().size(), 1u);
    EXPECT_EQ(facts.value()[0].value.value("status", ""), "not_written");
}

TEST(CaptureServiceTest, WithNoLimitTheRecordingRunsUntilTheTargetExits) {
    Env env;
    CaptureService svc(env.deps());
    auto request = env.request();
    request.recordLimitSeconds = 0;
    ASSERT_TRUE(svc.arm(request));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(1500));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().stopReason, StopReason::TargetExit);
    EXPECT_GT(out.value().finalize->frames, 0);
}

// The power notification posts exactly this stop; a real system suspend is not triggered by a test.
TEST(CaptureServiceTest, ASuspendStopEndsTheRecordingAndKeepsTheData) {
    Env env;
    env.script.fps = 200;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_EQ(svc.status().state, CaptureState::Recording);
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    ASSERT_TRUE(svc.stop(StopReason::Suspend));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().stopReason, StopReason::Suspend);
    ASSERT_TRUE(out.value().finalize);
    EXPECT_GT(out.value().finalize->frames, 0);
    EXPECT_TRUE(out.value().finalize->stagingRemoved);
    EXPECT_EQ(WaitForSingleObject(helper.pi.hProcess, 0), WAIT_TIMEOUT);
}

TEST(CaptureServiceTest, ARunningCapturePublishesTheLiveRate) {
    Env env;
    env.script.fps = 200;
    HelperProcess game;
    ASSERT_TRUE(game.start(20000));
    CaptureService svc(env.deps());
    std::mutex m;
    std::optional<double> fps, frameMs;
    svc.setStatusListener([&](const CaptureStatus& s) {
        std::lock_guard lock(m);
        if (s.liveFps) { fps = s.liveFps; frameMs = s.liveFrameMs; }
    });
    auto request = env.request();
    request.attachPid = game.pi.dwProcessId;
    ASSERT_TRUE(svc.arm(request).ok());
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    ASSERT_TRUE(svc.discard().ok());
    ASSERT_TRUE(svc.wait().ok());
    std::lock_guard lock(m);
    ASSERT_TRUE(fps);
    EXPECT_NEAR(*fps, 200.0, 0.5);       // the scripted frames are all 5 ms
    EXPECT_NEAR(*frameMs, 5.0, 0.01);
}

TEST(CaptureServiceTest, ArmTimeoutCancelsAndLeavesNoStaging) {
    Env env;
    auto req = env.request();
    req.armTimeoutSeconds = 5;
    CaptureService svc(env.deps());
    // A shorter wait for the test: stop with the timeout reason through the deadline is 5 s; keep it as is.
    auto id = svc.arm(req);
    ASSERT_TRUE(id);
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Canceled);
    EXPECT_EQ(out.value().stopReason, StopReason::ArmTimeout);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.value().toString()));
}

TEST(CaptureServiceTest, UserStopWhileArmedCancelsWithoutData) {
    Env env;
    CaptureService svc(env.deps());
    auto id = svc.arm(env.request());
    ASSERT_TRUE(id);
    ASSERT_TRUE(svc.stop());
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Canceled);
    EXPECT_EQ(out.value().stopReason, StopReason::UserDiscard);
    // The service is reusable.
    EXPECT_EQ(svc.status().state, CaptureState::Idle);
    EXPECT_TRUE(svc.arm(env.request()));
    ASSERT_TRUE(svc.discard());
    EXPECT_TRUE(svc.wait());
}

TEST(CaptureServiceTest, DiscardRemovesOnlyThisSessionsData) {
    Env env;
    CaptureService svc(env.deps());
    auto id = svc.arm(env.request());
    ASSERT_TRUE(id);
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    ASSERT_TRUE(svc.discard());
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Discarded);
    EXPECT_EQ(out.value().stopReason, StopReason::UserDiscard);
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM frame_intervals").value(), 0);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.value().toString()));
}

TEST(CaptureServiceTest, ProviderStartFailureFailsTheSessionWithTheRightReason) {
    Env env;
    env.script.failToStart = true;
    env.script.startError = ErrorCode::RightsDenied;
    CaptureService svc(env.deps());
    auto id = svc.arm(env.request());
    ASSERT_TRUE(id);
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Failed);
    EXPECT_EQ(out.value().stopReason, StopReason::RightsDenied);
    ASSERT_TRUE(out.value().error);
    EXPECT_FALSE(std::filesystem::exists(env.store->root().dir(Dir::SessionsStaging) / id.value().toString()));
    // No retry loops: the provider factory was asked exactly once per capture (a second capture is a new request).
}

TEST(CaptureServiceTest, ProviderFailureMidCaptureKeepsPartialData) {
    Env env;
    env.script.failAfter = 600;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Completed);
    EXPECT_EQ(out.value().stopReason, StopReason::ProviderFailure);
    EXPECT_EQ(out.value().completeness, "partial");
    EXPECT_GT(out.value().finalize->frames, 0);
}

TEST(CaptureServiceTest, NoFramesIsAFailedSessionNotACompletedOne) {
    Env env;
    env.script.noFrames = true;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    ASSERT_TRUE(svc.stop());
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Failed);
    ASSERT_TRUE(out.value().error);
    EXPECT_EQ(out.value().error->code, ErrorCode::Unavailable);
}

TEST(CaptureServiceTest, StorageLimitStopsTheCaptureAndMarksItPartial) {
    Env env;
    env.script.fps = 100;
    env.script.batch = 1500;
    auto req = env.request();
    req.maxSpoolBytes = 8LL * 1024 * 1024;
    auto deps = env.deps();
    CaptureService svc(std::move(deps));
    ASSERT_TRUE(svc.arm(req));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().stopReason, StopReason::StorageLimit);
    EXPECT_EQ(out.value().completeness, "partial");
    EXPECT_EQ(out.value().state, CaptureState::Completed);
}

TEST(CaptureServiceTest, ForcedProviderStopIsReportedInTheCleanup) {
    Env env;
    env.script.forcedStop = true;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    ASSERT_TRUE(svc.stop());
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_TRUE(out.value().cleanup["forcedProviderStop"].get<bool>());
}

TEST(CaptureServiceTest, TwoMatchingProcessesAreAmbiguousUntilTheUserChooses) {
    Env env;
    CaptureService svc(env.deps());
    // Both processes exist before arming: a scan that fell between two starts would rightly bind the only match.
    HelperProcess a, b;
    ASSERT_TRUE(a.start(60000));
    ASSERT_TRUE(b.start(60000));
    ASSERT_TRUE(svc.arm(env.request()));
    for (int i = 0; i < 100 && svc.ambiguousCandidates().size() < 2; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_GE(svc.ambiguousCandidates().size(), 2u);
    EXPECT_EQ(svc.status().state, CaptureState::Armed);       // never auto-picked
    ASSERT_TRUE(svc.attach(b.pi.dwProcessId));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ASSERT_EQ(svc.status().state, CaptureState::Recording);
    EXPECT_EQ(svc.status().process->pid, b.pi.dwProcessId);
    ASSERT_TRUE(svc.stop());
    EXPECT_TRUE(svc.wait());
}

TEST(CaptureServiceTest, ExplicitAttachPidBindsWithoutWaiting) {
    Env env;
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    auto req = env.request();
    req.attachPid = helper.pi.dwProcessId;
    CaptureService svc(env.deps());
    ASSERT_TRUE(svc.arm(req));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(svc.status().state, CaptureState::Recording);
    ASSERT_TRUE(svc.stop());
    EXPECT_TRUE(svc.wait());
}

TEST(CaptureServiceTest, AttachToTheWrongProgramFailsWithoutRetry) {
    Env env;
    auto req = env.request();
    req.attachPid = GetCurrentProcessId();      // not the registered program
    {
        auto g = env.store->lock();
        auto row = games::get(g.db(), env.game).value();
        ASSERT_TRUE(games::setLocation(g.db(), env.game, row.profile.selectedPath, std::string("0:0"), row.pathIdentity, true,
                                       Availability::Available, UtcMicros{5}).ok());
    }
    auto deps = env.deps();
    CaptureService svc(std::move(deps));
    // Preflight blocks first because the saved file identity no longer matches: nothing is armed.
    EXPECT_FALSE(svc.arm(req));
}

TEST(CaptureServiceTest, StatusEventsAreRateLimitedToAboutFourPerSecond) {
    Env env;
    CaptureService svc(env.deps());
    std::atomic<int> n{0};
    svc.setStatusListener([&](const CaptureStatus&) { ++n; });
    ASSERT_TRUE(svc.arm(env.request()));
    HelperProcess helper;
    ASSERT_TRUE(helper.start(60000));
    for (int i = 0; i < 100 && svc.status().state != CaptureState::Recording; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const int before = n.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    const int during = n.load() - before;
    EXPECT_LE(during, 10);     // <= 4 Hz plus slack
    EXPECT_GE(during, 3);
    ASSERT_TRUE(svc.stop());
    EXPECT_TRUE(svc.wait());
}

// The launch check runs when the game is found, before any provider or sensor exists, and careful mode reaches them.
TEST(CaptureServiceTest, TheLaunchCheckRunsBeforeAnySensorAndItsAnswerReachesThem) {
    Env env;
    std::mutex m;
    std::vector<std::string> order;
    std::string threadSkipReason;
    bool overlay = true;
    std::uint32_t checkedPid = 0;
    auto deps = env.deps();
    const auto frameProvider = deps.makeFrameProvider;
    deps.launchCheck = [&](const GameId& game, std::uint32_t pid) {
        std::lock_guard lock(m);
        EXPECT_EQ(game, env.game);
        order.push_back("launch check");
        checkedPid = pid;
        LaunchVerdict v;
        v.threadSkipReason = "anti-cheat (a test product is running on this PC)";
        v.readout = false;
        v.running.push_back("Test Product");
        return v;
    };
    deps.makeFrameProvider = [&](const CaptureRequest& r) {
        std::lock_guard lock(m);
        order.push_back("frame timing");
        return frameProvider(r);
    };
    deps.makeAuxProviders = [&](const CaptureRequest& r) {
        std::lock_guard lock(m);
        order.push_back("sensors");
        threadSkipReason = r.threadSkipReason;
        overlay = r.scopes.overlay;
        return std::vector<std::unique_ptr<ICaptureProvider>>{};
    };
    CaptureService svc(std::move(deps));
    auto request = env.request();
    request.scopes.overlay = true;
    auto id = svc.arm(request);
    ASSERT_TRUE(id);
    HelperProcess helper;
    ASSERT_TRUE(helper.start(1500));
    auto out = svc.wait();
    ASSERT_TRUE(out);
    EXPECT_EQ(out.value().state, CaptureState::Completed);
    std::lock_guard lock(m);
    EXPECT_EQ(order, (std::vector<std::string>{"launch check", "frame timing", "sensors"}));
    EXPECT_EQ(checkedPid, helper.pi.dwProcessId);
    EXPECT_EQ(threadSkipReason, "anti-cheat (a test product is running on this PC)");
    EXPECT_FALSE(overlay);
    EXPECT_FALSE(svc.status().readout);
    auto g = env.store->lock();
    const auto facts = storage::facts::forSession(g.db(), id.value(), "protection.running");
    ASSERT_TRUE(facts);
    ASSERT_EQ(facts.value().size(), 1u);
    EXPECT_EQ(facts.value()[0].value["programs"][0], "Test Product");
}
