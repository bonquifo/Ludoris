// PresentMonSession tests that need no PresentMon and no ETW rights: the reader pipeline, startup failure mapping and the
// forced-stop fallback run against self-owned cmd.exe helpers through the argumentsOverride hook. Nothing here starts
// PresentMon or a trace session.
#include "../../../src/capture/presentmon/presentmon_probe.h"
#include "../../../src/capture/presentmon/presentmon_session.h"

#include "../../../src/platform/uuid_gen.h"
#include "../../support/temp_dir.h"
#include "presentmon_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>

namespace ludoris::capture::presentmon {
namespace {

using testing::defaultHeaderLine;
using testing::defaultRow;
using testing::RecordingSink;
using testing::systemCmdExe;

PresentMonConfig surrogateConfig(RecordingSink& sink, std::vector<std::wstring> cmdArgs) {
    PresentMonConfig c;
    c.binaryPath = systemCmdExe();
    c.sessionId = newId<SessionTag>();
    c.target.pid = 4242;
    c.clock = testing::testClock();
    c.sink = &sink;
    c.startupGrace = std::chrono::milliseconds(300);
    c.gracefulStopTimeout = std::chrono::milliseconds(10'000);
    c.argumentsOverride = std::move(cmdArgs);
    return c;
}

std::filesystem::path writeFile(const ludoris::testing::TempDir& dir, const std::wstring& name, const std::string& content) {
    const auto p = dir.path() / name;
    std::ofstream out(p, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return p;
}

std::vector<std::wstring> typeFile(const std::filesystem::path& p) { return {L"/c", L"type " + p.wstring()}; }

bool waitForState(PresentMonSession& s, PresentMonState want, std::chrono::milliseconds timeout = std::chrono::seconds(20)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (s.state() == want) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return s.state() == want;
}

std::string fixtureWithRows(int rows, int firstId = 0) {
    std::string csv = defaultHeaderLine();
    for (int i = 0; i < rows; ++i)
        csv += defaultRow({{"TimeInQPC", std::to_string(10'000'000 + static_cast<std::int64_t>(firstId + i) * 83'333)}, {"PresentId", std::to_string(firstId + i)}});
    return csv;
}

TEST(PresentMonArgumentsTest, ExactVectorFromThePlan) {
    const auto args = buildPresentMonArguments(1234, "Ludoris-PM-abc", 1800);
    const std::vector<std::wstring> expected = {L"--process_id", L"1234", L"--output_stdout", L"--qpc_time", L"--no_track_input",
                                                L"--no_console_stats", L"--write_display_metadata", L"--session_name",
                                                L"Ludoris-PM-abc", L"--timed", L"1860", L"--terminate_after_timed"};
    EXPECT_EQ(args, expected);
    for (const char* banned : {"--restart_as_admin", "--track_frame_type", "--exclude_dropped", "--hotkey", "--stop_existing_session", "--multi_csv", "--terminate_on_proc_exit"})
        EXPECT_EQ(std::find(args.begin(), args.end(), fromUtf8(banned)), args.end()) << banned;
}

TEST(PresentMonArgumentsTest, WithoutALimitTheSafetyNetIsADay) {
    const auto args = buildPresentMonArguments(1234, "Ludoris-PM-abc", 0);
    const auto timed = std::find(args.begin(), args.end(), std::wstring(L"--timed"));
    ASSERT_NE(timed, args.end());
    EXPECT_EQ(*(timed + 1), L"86400");
}

TEST(PresentMonArgumentsTest, PcLatencyAndHybridPresentAddTheirSwitchesOnlyWhenAsked) {
    const auto with = [](const std::vector<std::wstring>& args, const wchar_t* flag) {
        return std::find(args.begin(), args.end(), std::wstring(flag)) != args.end();
    };
    const auto args = buildPresentMonArguments(1234, "Ludoris-PM-abc", 0, true, true);
    EXPECT_TRUE(with(args, L"--track_pc_latency"));
    EXPECT_TRUE(with(args, L"--track_hybrid_present"));
    EXPECT_FALSE(with(args, L"--no_track_display"));  // PC Latency cannot be asked for together with it
    const auto one = buildPresentMonArguments(1234, "Ludoris-PM-abc", 0, false, true);
    EXPECT_FALSE(with(one, L"--track_pc_latency"));
    EXPECT_TRUE(with(one, L"--track_hybrid_present"));
}

TEST(PresentMonArgumentsTest, SessionNameIsTheSessionId) {
    const auto id = newId<SessionTag>();
    EXPECT_EQ(presentMonSessionName(id), "Ludoris-PM-" + id.toString());
}

TEST(PresentMonExitMappingTest, CodesMapToErrors) {
    EXPECT_FALSE(mapPresentMonExit(0, "").has_value());
    const auto denied = mapPresentMonExit(6, "error: failed to start trace session: access denied.\n PresentMon requires either administrative privileges");
    ASSERT_TRUE(denied.has_value());
    EXPECT_EQ(denied->code, ErrorCode::RightsDenied);
    const auto conflict = mapPresentMonExit(6, "error: failed to start trace session: a session named Ludoris-PM-x already exists.");
    ASSERT_TRUE(conflict.has_value());
    EXPECT_EQ(conflict->code, ErrorCode::SessionConflict);
    EXPECT_EQ(mapPresentMonExit(6, "something else entirely")->code, ErrorCode::ProviderFailure);
    EXPECT_EQ(mapPresentMonExit(6, "")->code, ErrorCode::ProviderFailure);
    EXPECT_EQ(mapPresentMonExit(1, "error: unrecognized option")->code, ErrorCode::InvalidArgument);
    EXPECT_EQ(mapPresentMonExit(7, "")->code, ErrorCode::ProviderFailure);
    EXPECT_EQ(mapPresentMonExit(0xC0000005, "")->code, ErrorCode::ProviderFailure);
    EXPECT_NE(mapPresentMonExit(6, "access denied")->technicalDetail.find("exit code 6"), std::string::npos);
}

TEST(PresentMonSessionTest, ReaderStreamsRowsFromTheHelperIntoTheSink) {
    ludoris::testing::TempDir dir("pm-session");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space; cmd.exe quoting is not under test here";
    const auto file = writeFile(dir, L"fixture.csv", fixtureWithRows(100));
    RecordingSink sink;
    PresentMonSession session(surrogateConfig(sink, typeFile(file)));
    ASSERT_TRUE(session.start().ok());
    ASSERT_TRUE(waitForState(session, PresentMonState::Stopped));   // the helper ends by itself with exit code 0
    const auto stats = session.stats();
    EXPECT_EQ(stats.ingest.rowsRead, 100u);
    EXPECT_EQ(stats.ingest.framesAppFrame, 100u);
    EXPECT_EQ(stats.ingest.framesDisplayed, 100u);
    EXPECT_EQ(stats.exitCode.value(), 0u);
    EXPECT_EQ(sink.frames(FrameDomain::AppFrame).size(), 100u);
    EXPECT_EQ(stats.etwSessionName, session.sessionName());
    EXPECT_FALSE(session.failure().has_value());
    const auto stop = session.stop();
    ASSERT_TRUE(stop.ok());
    EXPECT_EQ(stop.value().kind, StopKind::AlreadyEnded);
    // The second call returns the first result.
    EXPECT_EQ(session.stop().value().kind, StopKind::AlreadyEnded);
    ASSERT_EQ(session.streams().streams().size(), 1u);
    EXPECT_EQ(session.streams().streams()[0].totalPresents, 100u);
    EXPECT_EQ(session.streams().recommend().status, RecommendationStatus::Recommended);
}

TEST(PresentMonSessionTest, DrainsAHighRowRateWithoutLosingRows) {
    ludoris::testing::TempDir dir("pm-flood");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space";
    const auto file = writeFile(dir, L"flood.csv", fixtureWithRows(20'000));   // about 5 MB through the pipe
    RecordingSink sink;
    PresentMonSession session(surrogateConfig(sink, typeFile(file)));
    ASSERT_TRUE(session.start().ok());
    ASSERT_TRUE(waitForState(session, PresentMonState::Stopped, std::chrono::seconds(60)));
    EXPECT_EQ(session.stats().ingest.rowsRead, 20'000u);
    EXPECT_EQ(sink.frames(FrameDomain::AppFrame).size(), 20'000u);
    EXPECT_EQ(session.stats().ingest.parseErrors, 0u);
}

TEST(PresentMonSessionTest, SessionNameIsRecordedBeforeAnythingIsLaunched) {
    ludoris::testing::TempDir dir("pm-before");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space";
    const auto file = writeFile(dir, L"f.csv", fixtureWithRows(3));
    RecordingSink sink;
    auto cfg = surrogateConfig(sink, typeFile(file));
    std::string recorded;
    PresentMonSession* self = nullptr;
    std::uint32_t pidSeenInCallback = 1;
    cfg.beforeStart = [&](const std::string& name) -> Status {
        recorded = name;
        pidSeenInCallback = self->providerPid();
        return Ok();
    };
    PresentMonSession session(std::move(cfg));
    self = &session;
    ASSERT_TRUE(session.start().ok());
    EXPECT_EQ(recorded, session.sessionName());
    EXPECT_EQ(pidSeenInCallback, 0u) << "the helper existed before the name was recorded";
    EXPECT_EQ(recorded.rfind("Ludoris-PM-", 0), 0u);
    ASSERT_TRUE(waitForState(session, PresentMonState::Stopped));
}

TEST(PresentMonSessionTest, FailedRecordingPreventsTheLaunch) {
    RecordingSink sink;
    auto cfg = surrogateConfig(sink, {L"/c", L"echo should-never-run"});
    cfg.beforeStart = [](const std::string&) -> Status { return makeError(ErrorCode::StoreBusy, Subsystem::Storage, "store busy"); };
    PresentMonSession session(std::move(cfg));
    const auto st = session.start();
    ASSERT_FALSE(st.ok());
    EXPECT_EQ(st.error().code, ErrorCode::StoreBusy);
    EXPECT_EQ(session.providerPid(), 0u);
    EXPECT_EQ(session.state(), PresentMonState::NotStarted);
}

TEST(PresentMonSessionTest, UnverifiedBinaryIsNotStarted) {
    RecordingSink sink;
    auto cfg = surrogateConfig(sink, {L"/c", L"echo nope"});
    cfg.verifyBinary = []() -> Status { return makeError(ErrorCode::IntegrityError, Subsystem::Capture, "hash mismatch"); };
    PresentMonSession session(std::move(cfg));
    const auto st = session.start();
    ASSERT_FALSE(st.ok());
    EXPECT_EQ(st.error().code, ErrorCode::IntegrityError);
    EXPECT_EQ(session.providerPid(), 0u);
}

TEST(PresentMonSessionTest, RejectsMissingSinkAndRelativeBinary) {
    PresentMonConfig c;
    c.binaryPath = systemCmdExe();
    c.target.pid = 1;
    EXPECT_EQ(PresentMonSession(c).start().error().code, ErrorCode::InvalidArgument);
    RecordingSink sink;
    c.sink = &sink;
    c.binaryPath = L"PresentMon.exe";
    EXPECT_EQ(PresentMonSession(c).start().error().code, ErrorCode::InvalidArgument);
    c.binaryPath = systemCmdExe();
    c.target.pid = 0;
    EXPECT_EQ(PresentMonSession(c).start().error().code, ErrorCode::InvalidArgument);
}

struct ExitCase {
    const wchar_t* script;
    ErrorCode expected;
};

TEST(PresentMonSessionTest, ExitDuringStartupIsMappedFromCodeAndStderr) {
    const ExitCase cases[] = {
        {L"echo error: failed to start trace session: access denied. 1>&2 & exit 6", ErrorCode::RightsDenied},
        {L"echo error: the trace session already exists. 1>&2 & exit 6", ErrorCode::SessionConflict},
        {L"echo some other reason 1>&2 & exit 6", ErrorCode::ProviderFailure},
        {L"echo error: unrecognized option 1>&2 & exit 1", ErrorCode::InvalidArgument},
        {L"exit 3", ErrorCode::ProviderFailure},
    };
    for (const auto& c : cases) {
        RecordingSink sink;
        PresentMonSession session(surrogateConfig(sink, {L"/c", c.script}));
        const auto st = session.start();
        ASSERT_FALSE(st.ok()) << toUtf8(c.script);
        EXPECT_EQ(st.error().code, c.expected) << toUtf8(c.script) << ": " << st.error().technicalDetail;
        EXPECT_EQ(session.state(), PresentMonState::Failed);
        EXPECT_TRUE(session.failure().has_value());
        EXPECT_EQ(sink.eventCount("provider_failure"), 1u);
        EXPECT_NE(session.stats().exitCode, std::nullopt);
        if (c.expected == ErrorCode::RightsDenied) EXPECT_NE(session.stats().stderrTail.find("access denied"), std::string::npos);
        EXPECT_TRUE(sink.frames().empty());
    }
}

TEST(PresentMonSessionTest, SchemaMismatchStopsTheHelperAndFailsTheSession) {
    ludoris::testing::TempDir dir("pm-schema");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space";
    auto header = defaultHeaderColumns();
    header.erase(std::find(header.begin(), header.end(), "MsBetweenAppStart"));
    const auto file = writeFile(dir, L"bad.csv", testing::joinCsv(header) + "\r\n" + defaultRow({}));
    RecordingSink sink;
    // The helper would keep running (ping) after printing the bad header: the adapter must stop it.
    PresentMonSession session(surrogateConfig(sink, {L"/c", L"type " + file.wstring() + L" & ping -n 60 127.0.0.1 >nul"}));
    (void)session.start();
    ASSERT_TRUE(waitForState(session, PresentMonState::Failed));
    ASSERT_TRUE(session.failure().has_value());
    EXPECT_EQ(session.failure()->code, ErrorCode::SchemaMismatch);
    EXPECT_NE(session.failure()->userMessage.find("MsBetweenAppStart"), std::string::npos);
    EXPECT_TRUE(sink.frames().empty());
    EXPECT_EQ(sink.eventCount("provider_schema_mismatch"), 1u);
}

TEST(PresentMonSessionTest, ForcedStopWhenTheHelperDoesNotExitGracefully) {
    RecordingSink sink;
    auto cfg = surrogateConfig(sink, {L"/c", L"ping -n 60 127.0.0.1 >nul"});
    cfg.gracefulStopTimeout = std::chrono::milliseconds(300);
    PresentMonSession session(std::move(cfg));
    ASSERT_TRUE(session.start().ok());
    EXPECT_EQ(session.state(), PresentMonState::Running);
    const auto stop = session.stop();
    ASSERT_TRUE(stop.ok());
    EXPECT_EQ(stop.value().kind, StopKind::Forced);
    EXPECT_TRUE(stop.value().forced());
    EXPECT_GE(stop.value().shutdownLatency.count(), 250);
    EXPECT_LT(stop.value().shutdownLatency.count(), 15'000);
    EXPECT_NE(stop.value().note.find("graceful stop timeout"), std::string::npos);
    EXPECT_EQ(session.state(), PresentMonState::Stopped);
    const auto stats = session.stats();
    EXPECT_TRUE(stats.forcedStop);
    ASSERT_TRUE(stats.shutdownLatencyMs.has_value());
    EXPECT_EQ(sink.eventCount("provider_forced_stop"), 1u);
    EXPECT_FALSE(stop.value().etwSessionLeftOver);
}

TEST(PresentMonSessionTest, ExplicitForcedStopDoesNotWait) {
    RecordingSink sink;
    auto cfg = surrogateConfig(sink, {L"/c", L"ping -n 60 127.0.0.1 >nul"});
    PresentMonSession session(std::move(cfg));
    ASSERT_TRUE(session.start().ok());
    const auto t0 = std::chrono::steady_clock::now();
    const auto stop = session.stop(/*forced=*/true);
    ASSERT_TRUE(stop.ok());
    EXPECT_EQ(stop.value().kind, StopKind::Forced);
    EXPECT_LT(std::chrono::steady_clock::now() - t0, std::chrono::seconds(8));
}

TEST(PresentMonSessionTest, DestroyingARunningSessionKillsTheHelper) {
    RecordingSink sink;
    std::uint32_t pid = 0;
    {
        PresentMonSession session(surrogateConfig(sink, {L"/c", L"ping -n 60 127.0.0.1 >nul"}));
        ASSERT_TRUE(session.start().ok());
        pid = session.providerPid();
        ASSERT_NE(pid, 0u);
    }
    UniqueHandle h(OpenProcess(SYNCHRONIZE, FALSE, pid));
    if (h) EXPECT_EQ(WaitForSingleObject(h.get(), 5000), static_cast<DWORD>(WAIT_OBJECT_0));
}

TEST(PresentMonSessionTest, RawCsvIsRetainedOnlyWhenAsked) {
    ludoris::testing::TempDir dir("pm-raw");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space";
    const std::string csv = fixtureWithRows(25);
    const auto file = writeFile(dir, L"in.csv", csv);
    {
        RecordingSink sink;
        auto cfg = surrogateConfig(sink, typeFile(file));
        cfg.rawCsvPath = dir.path() / L"raw.csv";
        PresentMonSession session(std::move(cfg));
        ASSERT_TRUE(session.start().ok());
        ASSERT_TRUE(waitForState(session, PresentMonState::Stopped));
        ASSERT_TRUE(session.stop().ok());
    }
    std::ifstream in(dir.path() / L"raw.csv", std::ios::binary);
    const std::string got((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(got, csv);
    {
        RecordingSink sink;
        PresentMonSession session(surrogateConfig(sink, typeFile(file)));
        ASSERT_TRUE(session.start().ok());
        ASSERT_TRUE(waitForState(session, PresentMonState::Stopped));
    }
    std::size_t files = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir.path())) {
        (void)e;
        ++files;
    }
    EXPECT_EQ(files, 2u) << "only in.csv and raw.csv may exist: the second session retained nothing";
}

TEST(PresentMonSessionTest, AmbiguousStreamsRaiseAnEvent) {
    ludoris::testing::TempDir dir("pm-ambig");
    if (dir.path().wstring().find(L' ') != std::wstring::npos) GTEST_SKIP() << "the temp path contains a space";
    std::string csv = defaultHeaderLine();
    for (int i = 0; i < 60; ++i) {
        const std::string t = std::to_string(10'000'000 + static_cast<std::int64_t>(i) * 83'333);
        csv += defaultRow({{"TimeInQPC", t}, {"PresentId", std::to_string(i)}});
        csv += defaultRow({{"TimeInQPC", t}, {"PresentId", std::to_string(i)}, {"SwapChainAddress", "0x000001F2A3B4F7E0"}});
    }
    const auto file = writeFile(dir, L"two.csv", csv);
    RecordingSink sink;
    PresentMonSession session(surrogateConfig(sink, typeFile(file)));
    ASSERT_TRUE(session.start().ok());
    ASSERT_TRUE(waitForState(session, PresentMonState::Stopped));
    EXPECT_EQ(session.streams().recommend().status, RecommendationStatus::Ambiguous);
    EXPECT_GE(sink.eventCount("stream_ambiguous"), 1u);
    ASSERT_TRUE(session.streams().select(session.streams().streams()[1].key).ok());
}

// ---- probe ------------------------------------------------------------------------------------------------------------

class FakeEnvironment final : public inventory::ICapabilityEnvironment {
public:
    Result<TokenFacts> tokenFacts() override { return facts; }
    inventory::ProbeOutcome probePdhCounter(std::string_view, std::string_view) override { return {}; }
    inventory::ProbeOutcome probePresentMonBinary() override { return binary; }
    inventory::ProbeOutcome probeGhidra() override { return {}; }
    TokenFacts facts;
    inventory::ProbeOutcome binary{MetricStatus::Ok, "verified"};
};

TEST(PresentMonProbeTest, RightsAndBinaryDecideTheStatus) {
    FakeEnvironment env;
    inventory::EnvironmentConfig cfg = testing::pinnedPresentMonConfig();

    env.facts.performanceLogUsersMember = true;
    auto ok = probePresentMon(env, cfg);
    EXPECT_EQ(ok.status, MetricStatus::Ok);
    EXPECT_EQ(ok.rightsStatus, MetricStatus::Ok);
    EXPECT_FALSE(ok.binaryPath.empty());
    EXPECT_TRUE(ok.canStartSession || ok.activeSessionCount.value_or(0) >= kEtwSessionLimit);

    env.facts = TokenFacts{};
    auto denied = probePresentMon(env, cfg);
    EXPECT_EQ(denied.status, MetricStatus::Denied);
    EXPECT_FALSE(denied.canStartSession);
    EXPECT_NE(denied.canStartReason.find("Performance Log Users"), std::string::npos);

    env.facts.elevated = true;
    env.binary = {MetricStatus::Invalid, "hash mismatch"};
    auto bad = probePresentMon(env, cfg);
    EXPECT_EQ(bad.status, MetricStatus::Invalid);
    EXPECT_FALSE(bad.canStartSession);
    EXPECT_NE(bad.reason.find("hash mismatch"), std::string::npos);

    env.binary = {MetricStatus::Unsupported, "not found"};
    EXPECT_EQ(probePresentMon(env, cfg).status, MetricStatus::Unsupported);
    const nlohmann::json j = bad;
    EXPECT_EQ(j["status"], "invalid");
}

TEST(PresentMonProbeTest, RealEnvironmentVerifiesThePinnedBinaryWithoutRunningIt) {
    const auto cfg = testing::pinnedPresentMonConfig();
    ASSERT_FALSE(cfg.presentMonPath.empty()) << "the pinned PresentMon binary was not found from the test executable";
    ASSERT_TRUE(verifyPresentMonBinary(cfg).ok());
    const auto probe = probePresentMon(cfg);
    EXPECT_EQ(probe.binary.status, MetricStatus::Ok) << probe.binary.reason;
    EXPECT_EQ(probe.binaryPath, cfg.presentMonPath);
    EXPECT_TRUE(probe.token.has_value());
    EXPECT_TRUE(probe.status == MetricStatus::Ok || probe.status == MetricStatus::Denied) << probe.reason;
    EXPECT_EQ(probe.canStartSession, probe.status == MetricStatus::Ok && probe.activeSessionCount.value_or(0) < kEtwSessionLimit);
}

TEST(PresentMonProbeTest, TamperedBinaryIsRefused) {
    ludoris::testing::TempDir dir("pm-tamper");
    const auto fake = dir.path() / L"PresentMon-2.6.1-x64.exe";
    {
        std::ofstream out(fake, std::ios::binary);
        out << "this is not PresentMon";
    }
    inventory::EnvironmentConfig cfg;
    cfg.presentMonPath = fake;
    cfg.presentMonLockPath = testing::pinnedPresentMonConfig().presentMonLockPath;
    const auto st = verifyPresentMonBinary(cfg);
    ASSERT_FALSE(st.ok());
    EXPECT_EQ(st.error().code, ErrorCode::IntegrityError);
}

}  // namespace
}  // namespace ludoris::capture::presentmon
