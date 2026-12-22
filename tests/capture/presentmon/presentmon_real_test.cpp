// Real PresentMon runs that need NO tracing rights (capture_real label). They use the pinned, verified binary through
// OwnedProcess. No game is involved: the only target is this test process itself. With the rights missing, PresentMon exits
// with code 6 and nothing is captured; if the rights exist the tests stop gracefully and verify that nothing is left behind.
#include "../../../src/capture/presentmon/etw_control.h"
#include "../../../src/capture/presentmon/presentmon_probe.h"
#include "../../../src/capture/presentmon/presentmon_session.h"

#include "../../../src/platform/uuid_gen.h"
#include "presentmon_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::capture::presentmon {
namespace {

using testing::RecordingSink;

std::string readAll(OwnedProcess& p) {
    std::string out;
    char buf[4096];
    for (;;) {
        auto n = p.readStdout(buf, sizeof(buf));
        if (!n || n.value() == 0) break;
        out.append(buf, n.value());
    }
    return out;
}

struct PmRun {
    std::uint32_t exitCode = 0;
    std::string out;
    std::string err;
};

PmRun runPresentMon(const std::filesystem::path& exe, std::vector<std::wstring> args) {
    OwnedProcessOptions o;
    o.executable = exe;
    o.arguments = std::move(args);
    auto p = OwnedProcess::start(o);
    EXPECT_TRUE(p.ok()) << (p.ok() ? "" : p.error().technicalDetail);
    PmRun r;
    if (!p.ok()) return r;
    r.out = readAll(*p.value());
    auto code = p.value()->wait(std::chrono::seconds(30));
    EXPECT_TRUE(code.ok());
    r.exitCode = code.valueOr(0xFFFFFFFF);
    (void)p.value()->waitStderrDrained(std::chrono::seconds(5));
    r.err = p.value()->stderrTail();
    return r;
}

// `logman query -ets` (what an operator would run): true when any Ludoris-PM session is listed.
bool logmanShowsLudorisSession() {
    wchar_t dir[MAX_PATH];
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    OwnedProcessOptions o;
    o.executable = std::filesystem::path(std::wstring(dir, n)) / L"logman.exe";
    o.arguments = {L"query", L"-ets"};
    auto p = OwnedProcess::start(o);
    if (!p.ok()) return false;
    const std::string text = readAll(*p.value());
    (void)p.value()->wait(std::chrono::seconds(30));
    return text.find("Ludoris-PM-") != std::string::npos;
}

class PresentMonRealTest : public ::testing::Test {
protected:
    void SetUp() override {
        config_ = testing::pinnedPresentMonConfig();
        ASSERT_FALSE(config_.presentMonPath.empty()) << "the pinned PresentMon binary was not found";
        ASSERT_TRUE(verifyPresentMonBinary(config_).ok()) << "the pinned PresentMon binary failed verification";
    }
    inventory::EnvironmentConfig config_;
};

TEST_F(PresentMonRealTest, HelpExitsWithCodeOneAndListsTheFlagsTheAdapterUses) {
    const PmRun r = runPresentMon(config_.presentMonPath, {L"--help"});
    EXPECT_EQ(r.exitCode, 1u);
    const std::string all = r.out + r.err;
    for (const char* flag : {"--process_id", "--output_stdout", "--qpc_time", "--no_track_input", "--no_console_stats", "--write_display_metadata",
                             "--session_name", "--timed", "--terminate_after_timed"})
        EXPECT_NE(all.find(flag), std::string::npos) << flag;
    EXPECT_EQ(mapPresentMonExit(r.exitCode, r.err)->code, ErrorCode::InvalidArgument);
}

TEST_F(PresentMonRealTest, UnknownArgumentExitsWithCodeOne) {
    const PmRun r = runPresentMon(config_.presentMonPath, {L"--this_is_not_an_option"});
    EXPECT_EQ(r.exitCode, 1u);
    EXPECT_NE((r.out + r.err).find("unrecognized option"), std::string::npos);
}

TEST_F(PresentMonRealTest, StartAgainstThisProcessIsRightsDeniedWithoutTracingRights) {
    const auto probe = probePresentMon(config_);
    RecordingSink sink;
    PresentMonConfig cfg;
    cfg.binaryPath = config_.presentMonPath;
    cfg.sessionId = newId<SessionTag>();
    cfg.target.pid = GetCurrentProcessId();   // harmless: this test process, never a game
    cfg.clock = SessionClock::start();
    cfg.sink = &sink;
    cfg.recordLimitSeconds = 30;
    cfg.verifyBinary = [&] { return verifyPresentMonBinary(config_); };
    std::string recorded;
    cfg.beforeStart = [&](const std::string& name) -> Status {
        recorded = name;
        return Ok();
    };
    PresentMonSession session(std::move(cfg));
    const auto started = session.start();
    EXPECT_EQ(recorded, session.sessionName());

    if (probe.status == MetricStatus::Ok) {
        // Rights exist on this machine, so PresentMon really started a trace session on this test process.
        std::cout << "[  NOTE   ] tracing rights exist; running the graceful stop and leftover check instead of the denial check\n";
        ASSERT_TRUE(started.ok()) << started.error().technicalDetail;
        const auto stop = session.stop();
        ASSERT_TRUE(stop.ok());
        std::cout << "[  NOTE   ] stop kind=" << toString(stop.value().kind) << " latency_ms=" << stop.value().shutdownLatency.count() << "\n";
        EXPECT_FALSE(stop.value().etwSessionLeftOver);
    } else {
        ASSERT_FALSE(started.ok()) << "PresentMon started although the probe reported: " << probe.reason;
        EXPECT_EQ(started.error().code, ErrorCode::RightsDenied) << started.error().technicalDetail;
        EXPECT_EQ(session.state(), PresentMonState::Failed);
        ASSERT_TRUE(session.stats().exitCode.has_value());
        EXPECT_EQ(*session.stats().exitCode, 6u);
        EXPECT_EQ(sink.eventCount("provider_failure"), 1u);
        EXPECT_TRUE(sink.frames().empty());
        ASSERT_TRUE(session.stop().ok());
    }
    auto leftover = listEtwSessions("Ludoris-PM-");
    ASSERT_TRUE(leftover.ok());
    EXPECT_TRUE(leftover.value().empty()) << "a Ludoris-PM session was left running";
    EXPECT_FALSE(logmanShowsLudorisSession()) << "logman query -ets lists a Ludoris-PM session";
}

TEST_F(PresentMonRealTest, ProbeNeverStartsAnything) {
    const auto before = listEtwSessions("Ludoris-");
    const auto probe = probePresentMon(config_);
    const auto after = listEtwSessions("Ludoris-");
    EXPECT_EQ(probe.binary.status, MetricStatus::Ok) << probe.binary.reason;
    if (before.ok() && after.ok()) EXPECT_EQ(before.value().size(), after.value().size());
}

}  // namespace
}  // namespace ludoris::capture::presentmon
