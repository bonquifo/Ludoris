// Real PresentMon tests for after the one-time rights setup (capture_real label). Every test that needs a trace session skips
// with a message while `frames.presentmon` is not ok. The target is this test process (never a game): no frames are expected,
// the point is the process and session lifecycle. The restricted-token test needs no rights and runs everywhere.
#include "../../../src/capture/presentmon/etw_control.h"
#include "../../../src/capture/presentmon/presentmon_probe.h"
#include "../../../src/capture/presentmon/presentmon_session.h"
#include "../../../src/platform/process_token.h"

#include "../../../src/platform/uuid_gen.h"
#include "presentmon_test_support.h"

#include <gtest/gtest.h>

#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <iostream>
#include <vector>

// Skips (with the reason) unless a trace session can really be started by this process.
#define REQUIRE_RIGHTS()                                                                                                        \
    do {                                                                                                                         \
        if (!probe_.canStartSession) GTEST_SKIP() << "frames.presentmon is " << toString(probe_.status) << ": " << probe_.canStartReason; \
    } while (false)

namespace ludoris::capture::presentmon {
namespace {

using testing::RecordingSink;

class PresentMonRightsTest : public ::testing::Test {
protected:
    void SetUp() override {
        config_ = testing::pinnedPresentMonConfig();
        ASSERT_FALSE(config_.presentMonPath.empty()) << "the pinned PresentMon binary was not found";
        ASSERT_TRUE(verifyPresentMonBinary(config_).ok());
        probe_ = probePresentMon(config_);
    }
    PresentMonConfig sessionConfig(RecordingSink& sink, std::chrono::milliseconds gracefulTimeout = std::chrono::seconds(10)) {
        PresentMonConfig cfg;
        cfg.binaryPath = config_.presentMonPath;
        cfg.sessionId = newId<SessionTag>();
        cfg.target.pid = GetCurrentProcessId();
        cfg.clock = SessionClock::start();
        cfg.sink = &sink;
        cfg.recordLimitSeconds = 60;
        cfg.gracefulStopTimeout = gracefulTimeout;
        cfg.verifyBinary = [this] { return verifyPresentMonBinary(config_); };
        return cfg;
    }
    static void expectNoLudorisSession() {
        auto left = listEtwSessions("Ludoris-PM-");
        ASSERT_TRUE(left.ok());
        EXPECT_TRUE(left.value().empty()) << "a Ludoris-PM session is still running: " << (left.value().empty() ? "" : left.value().front());
    }
    inventory::EnvironmentConfig config_;
    PresentMonProbe probe_;
};

TEST_F(PresentMonRightsTest, GracefulStopLatencyAndCleanEtw) {
    REQUIRE_RIGHTS();
    RecordingSink sink;
    PresentMonSession session(sessionConfig(sink));
    ASSERT_TRUE(session.start().ok());
    EXPECT_EQ(session.state(), PresentMonState::Running);
    Sleep(3000);   // let PresentMon establish its session and run for a moment
    ASSERT_TRUE(listEtwSessions(session.sessionName()).ok());
    EXPECT_EQ(listEtwSessions(session.sessionName()).value().size(), 1u) << "the named session must exist while running";
    const auto stop = session.stop();
    ASSERT_TRUE(stop.ok());
    std::cout << "[  RESULT ] graceful stop: kind=" << toString(stop.value().kind) << " latency_ms=" << stop.value().shutdownLatency.count()
              << " process_exit_latency_ms=" << (stop.value().processExitLatency ? stop.value().processExitLatency->count() : -1) << "\n";
    EXPECT_EQ(stop.value().kind, StopKind::Graceful) << stop.value().note;
    EXPECT_EQ(stop.value().exitCode.value_or(99), 0u);
    EXPECT_LT(stop.value().shutdownLatency.count(), 10'000);
    EXPECT_FALSE(stop.value().etwSessionLeftOver);
    expectNoLudorisSession();
}

TEST_F(PresentMonRightsTest, ForcedStopFallbackLeavesNoSession) {
    REQUIRE_RIGHTS();
    RecordingSink sink;
    PresentMonSession session(sessionConfig(sink, std::chrono::milliseconds(1)));   // graceful path cannot finish in 1 ms
    ASSERT_TRUE(session.start().ok());
    const auto stop = session.stop();
    ASSERT_TRUE(stop.ok());
    std::cout << "[  RESULT ] forced stop: kind=" << toString(stop.value().kind) << " latency_ms=" << stop.value().shutdownLatency.count() << "\n";
    // Stopping a few milliseconds after start races PresentMon's own initialisation. Three honest outcomes exist: the stop was
    // forced, PresentMon finished within the 1 ms grace, or PresentMon had not finished starting and exited non-zero by
    // itself once its trace session was stopped, which is reported as provider_failed (seen about one run in ten on the
    // development host). A real forced stop is covered by ExplicitForcedStopTerminatesTheHelperAndStopsTheNamedSession. What
    // this test guarantees in every case is cleanup, below.
    EXPECT_TRUE(stop.value().forced() || stop.value().kind == StopKind::Graceful || stop.value().kind == StopKind::ProviderFailed)
        << "unexpected stop kind " << toString(stop.value().kind);
    if (stop.value().kind == StopKind::ProviderFailed) EXPECT_TRUE(stop.value().exitCode.has_value()) << "a failed helper must report its exit code";
    EXPECT_FALSE(stop.value().etwSessionLeftOver);
    expectNoLudorisSession();
}

TEST_F(PresentMonRightsTest, ExplicitForcedStopTerminatesTheHelperAndStopsTheNamedSession) {
    REQUIRE_RIGHTS();
    RecordingSink sink;
    PresentMonSession session(sessionConfig(sink));
    ASSERT_TRUE(session.start().ok());
    const auto stop = session.stop(/*forced=*/true);
    ASSERT_TRUE(stop.ok());
    EXPECT_EQ(stop.value().kind, StopKind::Forced);
    EXPECT_TRUE(session.stats().forcedStop);
    EXPECT_FALSE(stop.value().etwSessionLeftOver);
    expectNoLudorisSession();
}

TEST_F(PresentMonRightsTest, KillingTheOwnedPresentMonIsAProviderFailure) {
    REQUIRE_RIGHTS();
    RecordingSink sink;
    PresentMonSession session(sessionConfig(sink));
    ASSERT_TRUE(session.start().ok());
    UniqueHandle h(OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, session.providerPid()));
    ASSERT_TRUE(h);
    ASSERT_TRUE(TerminateProcess(h.get(), 77));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (session.state() == PresentMonState::Running && std::chrono::steady_clock::now() < deadline) Sleep(20);
    EXPECT_EQ(session.state(), PresentMonState::Failed);
    ASSERT_TRUE(session.failure().has_value());
    EXPECT_EQ(session.failure()->code, ErrorCode::ProviderFailure);
    EXPECT_EQ(sink.eventCount("provider_failure"), 1u);
    const auto stop = session.stop();   // must clean up the ETW session the killed process left behind
    ASSERT_TRUE(stop.ok());
    EXPECT_FALSE(stop.value().etwSessionLeftOver);
    expectNoLudorisSession();
}

// ---- needs no rights ---------------------------------------------------------------------------------------------------

// A restricted copy of our own token with Administrators and Performance Log Users set deny-only and every privilege removed
// can never open a trace session, whatever the real account holds. CreateProcessAsUser needs no extra privilege for a
// restricted version of the caller's own primary token.
TEST_F(PresentMonRightsTest, RestrictedTokenWithoutTheTracingGroupsIsRightsDenied) {
    // Observed in the second elevated run: a restricted token derived from an ELEVATED token cannot start a console child
    // at all (0xC0000142, STATUS_DLL_INIT_FAILED), so the path under test is unreachable there. Ludoris never runs elevated.
    {
        const auto facts = ludoris::queryTokenFacts();
        ASSERT_TRUE(facts.ok());
        if (facts.value().elevated) GTEST_SKIP() << "restricted-token child processes cannot start from an elevated token";
    }
    HANDLE raw = nullptr;
    ASSERT_TRUE(OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY, &raw));
    UniqueHandle token(raw);

    DWORD needed = 0;
    GetTokenInformation(token.get(), TokenGroups, nullptr, 0, &needed);
    std::vector<unsigned char> buffer(needed);
    ASSERT_TRUE(GetTokenInformation(token.get(), TokenGroups, buffer.data(), needed, &needed));
    const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(buffer.data());

    std::vector<SID_AND_ATTRIBUTES> deny;
    for (const wchar_t* sidText : {L"S-1-5-32-544", L"S-1-5-32-559"}) {
        PSID sid = nullptr;
        ASSERT_TRUE(ConvertStringSidToSidW(sidText, &sid));
        for (DWORD i = 0; i < groups->GroupCount; ++i)
            if (EqualSid(groups->Groups[i].Sid, sid)) deny.push_back({groups->Groups[i].Sid, 0});
        LocalFree(sid);
    }
    HANDLE restrictedRaw = nullptr;
    ASSERT_TRUE(CreateRestrictedToken(token.get(), DISABLE_MAX_PRIVILEGE, static_cast<DWORD>(deny.size()), deny.empty() ? nullptr : deny.data(), 0,
                                      nullptr, 0, nullptr, &restrictedRaw))
        << "CreateRestrictedToken failed: " << GetLastError();
    UniqueHandle restricted(restrictedRaw);

    const std::string sessionName = "Ludoris-PM-" + newUuid().toString();
    OwnedProcessOptions o;
    o.executable = config_.presentMonPath;
    o.arguments = buildPresentMonArguments(GetCurrentProcessId(), sessionName, 5);
    o.primaryToken = restricted.get();
    auto p = OwnedProcess::start(o);
    ASSERT_TRUE(p.ok()) << p.error().technicalDetail;
    // Drain stdout so it can never block, then wait for the verdict.
    char buf[4096];
    while (true) {
        auto n = p.value()->readStdout(buf, sizeof(buf));
        if (!n || n.value() == 0) break;
    }
    auto code = p.value()->wait(std::chrono::seconds(30));
    ASSERT_TRUE(code.ok());
    (void)p.value()->waitStderrDrained(std::chrono::seconds(5));
    const std::string err = p.value()->stderrTail();
    (void)stopEtwSession(sessionName);   // our own name; a no-op unless the denial unexpectedly did not happen
    EXPECT_EQ(code.value(), 6u) << err;
    const auto mapped = mapPresentMonExit(code.value(), err);
    ASSERT_TRUE(mapped.has_value());
    EXPECT_EQ(mapped->code, ErrorCode::RightsDenied) << err;
}

}  // namespace
}  // namespace ludoris::capture::presentmon
