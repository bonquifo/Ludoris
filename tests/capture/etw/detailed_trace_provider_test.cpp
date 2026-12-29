// DetailedTraceProvider tests (B3.9) against a SCRIPTED ETW (no rights needed): tier selection from the token, per-tier error
// recording, no retry, partial failure, stop order, session cleanup and the full decode -> filter -> aggregate -> sample path
// with synthetic records. Nothing here measures anything.
#include "../../../src/capture/etw/detailed_trace_provider.h"
#include "../../../src/platform/uuid_gen.h"
#include "etw_test_support.h"

#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <optional>
#include <thread>

namespace ludoris::capture::etw {
namespace {

using namespace testing;
using namespace std::chrono_literals;

constexpr std::uint32_t kPid = 100;

TokenFacts userToken() { return TokenFacts{false, true, false, false}; }          // Performance Log Users member, not elevated
TokenFacts adminToken(bool profilePrivilege) { return TokenFacts{true, true, true, profilePrivilege}; }

class EtwProviderTest : public ::testing::Test {
protected:
    void SetUp() override {
        clock_ = std::make_unique<SessionClock>(SessionClock::start());
        tickScale().base = clock_->metadata().originQpcTicks;
        tickScale().freq = clock_->metadata().qpcFrequency;
        session_ = newId<SessionTag>();
    }
    void TearDown() override { tickScale() = TickScale{}; }

    DetailedTraceOptions options(const TokenFacts& token) {
        DetailedTraceOptions o;
        o.disclosureAccepted = true;
        o.token = token;
        o.api = api_;
        o.flushInterval = 20ms;
        o.deliveryAllowance = 60s;                  // event time drives the watermark in these short tests
        o.consumerJoinTimeout = 500ms;
        return o;
    }
    void makeApi(ScriptedEtwApi::Script script = {}) {
        if (script.threads.empty()) script.threads = {11, 12};
        api_ = std::make_shared<ScriptedEtwApi>(std::move(script));
    }
    ProviderContext context() {
        ProviderContext c;
        c.session = session_;
        c.process.pid = kPid;
        c.clock = clock_.get();
        c.sink = &sink_;
        c.onFailure = [this](StopReason r, const Error& e) {
            std::lock_guard<std::mutex> lock(failureMutex_);
            failures_.push_back({r, e});
        };
        return c;
    }
    std::string detailName() const { return detailSessionName(session_); }
    std::string kernelName() const { return kernelSessionName(session_); }
    std::size_t failureCount() {
        std::lock_guard<std::mutex> lock(failureMutex_);
        return failures_.size();
    }
    static bool isLudoris(const std::string& name) { return name.rfind("Ludoris-", 0) == 0; }

    std::unique_ptr<SessionClock> clock_;
    SessionId session_;
    EtwSink sink_;
    std::shared_ptr<ScriptedEtwApi> api_;
    std::mutex failureMutex_;
    std::vector<std::pair<StopReason, Error>> failures_;
};

// ---- planning -------------------------------------------------------------------------------------------------

TEST(EtwTierPlanTest, TokenDecidesTheTiers) {
    auto p = planTiers(userToken(), false);
    EXPECT_TRUE(p.tierU);
    EXPECT_FALSE(p.tierK);
    EXPECT_FALSE(p.tierP);
    EXPECT_NE(p.kNote.find("not elevated"), std::string::npos);

    p = planTiers(adminToken(false), false);
    EXPECT_TRUE(p.tierK);
    EXPECT_FALSE(p.tierP);
    EXPECT_NE(p.pNote.find("SeSystemProfilePrivilege"), std::string::npos);

    p = planTiers(adminToken(true), false);
    EXPECT_TRUE(p.tierU && p.tierK && p.tierP);

    // Not elevated but holding the privilege (a filtered admin token): P still needs K.
    p = planTiers(TokenFacts{false, true, false, true}, false);
    EXPECT_FALSE(p.tierK);
    EXPECT_FALSE(p.tierP);

    // The validation knob attempts K and P regardless, only to record the exact error.
    p = planTiers(userToken(), true);
    EXPECT_TRUE(p.tierU && p.tierK && p.tierP);
}

TEST(EtwStatusTest, Win32ErrorsMapToMetricStatuses) {
    EXPECT_EQ(metricStatusForWin32(5), MetricStatus::Denied);
    EXPECT_EQ(metricStatusForWin32(1314), MetricStatus::Denied);
    EXPECT_EQ(metricStatusForWin32(50), MetricStatus::Unsupported);
    EXPECT_EQ(metricStatusForWin32(1168), MetricStatus::Unsupported);
    EXPECT_EQ(metricStatusForWin32(183), MetricStatus::NotCollected);
}

// ---- start ----------------------------------------------------------------------------------------------------

TEST_F(EtwProviderTest, RefusesWithoutTheDisclosure) {
    makeApi();
    auto o = options(userToken());
    o.disclosureAccepted = false;
    DetailedTraceProvider provider(o);
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(api_->callCount("startSession"), 0u);
    EXPECT_TRUE(sink_.samples().empty());
    EXPECT_EQ(provider.name(), "detailed_etw");
    const auto report = provider.stop();                         // safe after a refused start
    EXPECT_TRUE(report.released.empty());
}

TEST_F(EtwProviderTest, TierUOnlyForAnUnelevatedPerformanceLogUser) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    EXPECT_EQ(api_->running(), (std::vector<std::string>{detailName()}));
    EXPECT_EQ(api_->callCount("startSession:Ludoris-Kernel"), 0u);       // Tier K is not even attempted
    EXPECT_EQ(api_->callCount("setSystemFlags"), 0u);
    EXPECT_EQ(api_->callCount("enablePrivilege"), 0u);
    ASSERT_EQ(api_->specs().size(), 1u);
    EXPECT_FALSE(api_->specs()[0].systemLogger);
    EXPECT_EQ(api_->specs()[0].name, "Ludoris-Detail-" + session_.toString());

    // The four manifest providers with the chosen keywords; the PID filter only on Kernel-File.
    const auto enables = api_->enables();
    ASSERT_EQ(enables.size(), 4u);
    EXPECT_EQ(enables[0].label, "Microsoft-Windows-Kernel-File");
    EXPECT_EQ(enables[0].matchAnyKeyword, 0x380u);                          // create, read, write
    EXPECT_EQ(enables[0].pidFilter, (std::vector<std::uint32_t>{kPid}));
    EXPECT_EQ(enables[1].label, "Microsoft-Windows-Kernel-Disk");
    EXPECT_EQ(enables[1].matchAnyKeyword, 0x8000000000000000ull);
    EXPECT_TRUE(enables[1].pidFilter.empty());
    EXPECT_EQ(enables[2].label, "Microsoft-Windows-Kernel-Process");
    EXPECT_TRUE(enables[2].pidFilter.empty());
    EXPECT_EQ(enables[3].label, "Microsoft-Windows-Kernel-Memory");
    EXPECT_EQ(enables[3].matchAnyKeyword, 0x80u);

    const auto tiers = provider.tiers();
    EXPECT_TRUE(tiers["U"]["started"].get<bool>());
    EXPECT_FALSE(tiers["K"]["attempted"].get<bool>());
    EXPECT_FALSE(tiers["P"]["attempted"].get<bool>());
    EXPECT_NE(tiers["K"]["reason"].get<std::string>().find("not elevated"), std::string::npos);
    EXPECT_EQ(tiers["U"]["stages"][0]["stage"], "StartTraceW");
    EXPECT_EQ(tiers["U"]["stages"][0]["win32"], 0);
    provider.stop();
    EXPECT_TRUE(api_->running().empty());
}

TEST_F(EtwProviderTest, UnavailableTiersYieldExplicitNonOkSamplesWithoutValues) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    provider.stop();
    const auto nonOk = sink_.nonOk();
    ASSERT_FALSE(nonOk.empty());
    std::map<std::string, SensorSample> byId;
    for (const auto& s : nonOk) {
        EXPECT_FALSE(s.value.has_value()) << s.metricId;                   // never a value, never 0
        EXPECT_EQ(s.source, "etw");
        EXPECT_EQ(s.intervalStart.value, s.intervalEnd.value);
        EXPECT_EQ(s.entityId, "pid:100");
        EXPECT_FALSE(s.reason.empty()) << s.metricId;
        EXPECT_TRUE(byId.emplace(s.metricId, s).second) << "exactly one marker per metric: " << s.metricId;
    }
    // Tier K is missing: the scheduler and hard-fault families say so, with the reason.
    for (const char* id : {"etw.thread.cpu_ms", "etw.thread.ready_ms", "etw.thread.wait_count", "etw.process.cpu_ms",
                           "etw.process.ready_ms", "etw.process.wait_count", "etw.process.hard_faults", "etw.process.hard_fault_bytes"}) {
        ASSERT_EQ(byId.count(id), 1u) << id;
        EXPECT_EQ(byId[id].status, MetricStatus::Denied) << id;
        EXPECT_NE(byId[id].reason.find("needs elevated detailed trace"), std::string::npos) << id;
    }
    EXPECT_EQ(byId["etw.thread.cpu_ms"].scope, MetricScope::Thread);
    EXPECT_EQ(byId["etw.process.cpu_ms"].scope, MetricScope::Process);
    // CPU sampling needs Tier P.
    ASSERT_EQ(byId.count("etw.cpu_sampling"), 1u);
    EXPECT_EQ(byId["etw.cpu_sampling"].status, MetricStatus::Unsupported);
    // Tier U works: no marker for the file and disk families.
    EXPECT_EQ(byId.count("etw.process.file_io_ops"), 0u);
    EXPECT_EQ(byId.count("etw.process.disk_read_bytes"), 0u);
    EXPECT_EQ(byId.count("etw.process.ws_swap_out_pages"), 0u);
    EXPECT_EQ(sink_.eventCount("detailed_trace_tiers"), 1u);
}

TEST_F(EtwProviderTest, DeniedTierUIsRecordedVerbatimAndNeverRetried) {
    ScriptedEtwApi::Script script;
    script.startFailure["Ludoris-Detail"] = 5;                              // ERROR_ACCESS_DENIED
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::RightsDenied);
    EXPECT_FALSE(s.error().retryable);
    const auto detail = nlohmann::json::parse(s.error().technicalDetail);
    EXPECT_TRUE(detail["U"]["attempted"].get<bool>());
    EXPECT_FALSE(detail["U"]["started"].get<bool>());
    EXPECT_EQ(detail["U"]["stages"][0]["stage"], "StartTraceW");
    EXPECT_EQ(detail["U"]["stages"][0]["win32"], 5);
    EXPECT_EQ(detail["U"]["stages"][0]["text"], "Access is denied.");
    EXPECT_EQ(api_->callCount("startSession"), 1u);                         // no retry
    EXPECT_EQ(api_->callCount("openTrace"), 0u);
    EXPECT_TRUE(api_->running().empty());
    EXPECT_TRUE(sink_.samples().empty());
    // stop() after a failed start is safe and idempotent.
    const auto report = provider.stop();
    provider.stop();
    EXPECT_TRUE(report.released.empty());
    EXPECT_EQ(api_->callCount("stopSession"), 0u);                          // nothing of ours was running
    EXPECT_EQ(api_->callCount("startSession"), 1u);
}

TEST_F(EtwProviderTest, UnsupportedAndOtherFailuresAreDistinguished) {
    ScriptedEtwApi::Script script;
    script.startFailure["Ludoris-Detail"] = 50;                             // ERROR_NOT_SUPPORTED
    makeApi(script);
    DetailedTraceProvider p1(options(userToken()));
    auto s = p1.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::Unsupported);

    ScriptedEtwApi::Script other;
    other.startFailure["Ludoris-Detail"] = 183;                             // ERROR_ALREADY_EXISTS
    makeApi(other);
    DetailedTraceProvider p2(options(userToken()));
    s = p2.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::ProviderFailure);
}

TEST_F(EtwProviderTest, KernelTierDeniedButTierUWorksStartsWithThePartialResult) {
    ScriptedEtwApi::Script script;
    script.startFailure["Ludoris-Kernel"] = 5;
    makeApi(script);
    DetailedTraceProvider provider(options(adminToken(true)));
    ASSERT_TRUE(provider.start(context()).ok());                            // at least one tier works
    EXPECT_EQ(api_->callCount("startSession:Ludoris-Kernel"), 1u);          // attempted once, never retried
    EXPECT_EQ(api_->callCount("setSystemFlags"), 0u);
    EXPECT_EQ(api_->callCount("enablePrivilege"), 0u);                      // Tier P needs Tier K
    EXPECT_EQ(api_->running(), (std::vector<std::string>{detailName()}));
    const auto tiers = provider.tiers();
    EXPECT_TRUE(tiers["U"]["started"].get<bool>());
    EXPECT_TRUE(tiers["K"]["attempted"].get<bool>());
    EXPECT_FALSE(tiers["K"]["started"].get<bool>());
    EXPECT_EQ(tiers["K"]["stages"][0]["win32"], 5);
    EXPECT_EQ(tiers["K"]["stages"][0]["text"], "Access is denied.");
    EXPECT_FALSE(tiers["P"]["attempted"].get<bool>());
    EXPECT_NE(tiers["P"]["reason"].get<std::string>().find("Tier K did not start"), std::string::npos);
    provider.stop();
    // The scheduler family is marked Denied with the exact error in the reason.
    const auto cpu = sink_.byMetric("etw.thread.cpu_ms");
    ASSERT_EQ(cpu.size(), 1u);
    EXPECT_EQ(cpu[0].status, MetricStatus::Denied);
    EXPECT_NE(cpu[0].reason.find("returned 5 (Access is denied.)"), std::string::npos);
}

TEST_F(EtwProviderTest, KernelAndProfileTiersUseTheDocumentedFlags) {
    makeApi();
    DetailedTraceProvider provider(options(adminToken(true)));
    ASSERT_TRUE(provider.start(context()).ok());
    EXPECT_EQ(api_->running().size(), 2u);
    ASSERT_EQ(api_->specs().size(), 2u);
    EXPECT_EQ(api_->specs()[0].name, detailName());
    EXPECT_EQ(api_->specs()[1].name, kernelName());
    EXPECT_TRUE(api_->specs()[1].systemLogger);                              // EVENT_TRACE_SYSTEM_LOGGER_MODE
    const unsigned long expected = EVENT_TRACE_FLAG_CSWITCH | EVENT_TRACE_FLAG_DISPATCHER | EVENT_TRACE_FLAG_THREAD |
                                   EVENT_TRACE_FLAG_PROCESS | EVENT_TRACE_FLAG_DISK_IO | EVENT_TRACE_FLAG_DISK_IO_INIT |
                                   EVENT_TRACE_FLAG_FILE_IO | EVENT_TRACE_FLAG_FILE_IO_INIT | EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS |
                                   EVENT_TRACE_FLAG_IMAGE_LOAD | EVENT_TRACE_FLAG_VIRTUAL_ALLOC;
    const auto masks = api_->flagMasks();
    ASSERT_EQ(masks.size(), 2u);
    EXPECT_EQ(masks[0], expected);
    EXPECT_EQ(masks[1], expected | EVENT_TRACE_FLAG_PROFILE);                // Tier P adds PROFILE
    // Order: user session first, then the kernel session, then the privilege, then the profile flag.
    EXPECT_LT(api_->indexOf("startSession:Ludoris-Detail"), api_->indexOf("startSession:Ludoris-Kernel"));
    EXPECT_LT(api_->indexOf("startSession:Ludoris-Kernel"), api_->indexOf("enablePrivilege"));
    const auto tiers = provider.tiers();
    EXPECT_TRUE(tiers["K"]["started"].get<bool>());
    EXPECT_TRUE(tiers["P"]["started"].get<bool>());
    provider.stop();
    // Everything is available: no marker samples.
    EXPECT_TRUE(sink_.nonOk().empty());
}

TEST_F(EtwProviderTest, ProfilePrivilegeFailureLeavesTierKRunningAndMarksSamplingUnsupported) {
    ScriptedEtwApi::Script script;
    script.privilege = 1300;                                                // ERROR_NOT_ALL_ASSIGNED
    makeApi(script);
    DetailedTraceProvider provider(options(adminToken(true)));
    ASSERT_TRUE(provider.start(context()).ok());
    EXPECT_EQ(api_->running().size(), 2u);
    EXPECT_EQ(api_->flagMasks().size(), 1u);                                // no PROFILE update
    const auto tiers = provider.tiers();
    EXPECT_TRUE(tiers["K"]["started"].get<bool>());
    EXPECT_TRUE(tiers["P"]["attempted"].get<bool>());
    EXPECT_FALSE(tiers["P"]["started"].get<bool>());
    EXPECT_EQ(tiers["P"]["stages"][0]["win32"], 1300);
    provider.stop();
    const auto sampling = sink_.byMetric("etw.cpu_sampling");
    ASSERT_EQ(sampling.size(), 1u);
    EXPECT_EQ(sampling[0].status, MetricStatus::Unsupported);
    EXPECT_FALSE(sampling[0].value.has_value());
    EXPECT_TRUE(sink_.byMetric("etw.thread.cpu_ms").empty());              // Tier K works: no marker for the scheduler family
}

TEST_F(EtwProviderTest, KernelFlagsRejectedStopsOurKernelSessionAndKeepsTierU) {
    ScriptedEtwApi::Script script;
    script.setFlagsFailure = 87;
    makeApi(script);
    DetailedTraceProvider provider(options(adminToken(false)));
    ASSERT_TRUE(provider.start(context()).ok());
    EXPECT_EQ(api_->running(), (std::vector<std::string>{detailName()}));   // the half-configured kernel session is gone
    EXPECT_GE(api_->callCount("stopSession:Ludoris-Kernel"), 1u);
    EXPECT_FALSE(provider.tiers()["K"]["started"].get<bool>());
    provider.stop();
}

TEST_F(EtwProviderTest, RefusedImageAndAllocationFlagsAreLeftOutAndTheTierStillRuns) {
    ScriptedEtwApi::Script script;
    script.setFlagsResults = {87, 0};
    makeApi(script);
    DetailedTraceProvider provider(options(adminToken(false)));
    ASSERT_TRUE(provider.start(context()).ok());
    const auto masks = api_->flagMasks();
    ASSERT_EQ(masks.size(), 2u);
    EXPECT_NE(masks[0] & EVENT_TRACE_FLAG_VIRTUAL_ALLOC, 0u);
    EXPECT_EQ(masks[1] & (EVENT_TRACE_FLAG_VIRTUAL_ALLOC | EVENT_TRACE_FLAG_IMAGE_LOAD), 0u);
    EXPECT_TRUE(provider.tiers()["K"]["started"].get<bool>());
    provider.stop();
}

TEST_F(EtwProviderTest, WhatWasLearnedIsReportedAsFactsAtTheEnd) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    provider.stop();
    EXPECT_EQ(sink_.eventCount("fact:modules_summary"), 1u);
    EXPECT_EQ(sink_.eventCount("fact:gpu_paging"), 1u);
    // An unelevated trace counts no memory requests and no wake-ups: no fact rather than zeros.
    EXPECT_EQ(sink_.eventCount("fact:alloc"), 0u);
    EXPECT_EQ(sink_.eventCount("fact:wake_pairs"), 0u);
}

TEST_F(EtwProviderTest, OneProviderFailingMarksOnlyItsFamily) {
    ScriptedEtwApi::Script script;
    script.enableFailure["Microsoft-Windows-Kernel-Disk"] = 5;
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    provider.stop();
    EXPECT_TRUE(sink_.byMetric("etw.process.file_io_ops").empty());
    const auto disk = sink_.byMetric("etw.process.disk_read_bytes");
    ASSERT_EQ(disk.size(), 1u);
    EXPECT_EQ(disk[0].status, MetricStatus::NotCollected);
    EXPECT_NE(disk[0].reason.find("started without this provider"), std::string::npos);
}

TEST_F(EtwProviderTest, NoProviderEnabledStopsTheSessionAndFails) {
    ScriptedEtwApi::Script script;
    for (const char* label : {"Microsoft-Windows-Kernel-File", "Microsoft-Windows-Kernel-Disk", "Microsoft-Windows-Kernel-Process",
                              "Microsoft-Windows-Kernel-Memory"})
        script.enableFailure[label] = 5;
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::RightsDenied);
    EXPECT_TRUE(api_->running().empty());
    EXPECT_EQ(api_->callCount("startSession"), 1u);
    EXPECT_EQ(api_->callCount("openTrace"), 0u);
}

TEST_F(EtwProviderTest, RejectedPidFilterFallsBackToNoFilter) {
    ScriptedEtwApi::Script script;
    script.pidFilterRejected.insert("Microsoft-Windows-Kernel-File");
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    const auto enables = api_->enables();
    ASSERT_EQ(enables.size(), 5u);                                          // File with the filter, File without, then the rest
    EXPECT_FALSE(enables[0].pidFilter.empty());
    EXPECT_TRUE(enables[1].pidFilter.empty());
    EXPECT_EQ(enables[1].label, "Microsoft-Windows-Kernel-File");
    const auto stages = provider.tiers()["U"]["stages"];
    bool recorded = false;
    for (const auto& st : stages)
        if (st["win32"] == 87 && st["note"].get<std::string>().find("pid filter rejected") != std::string::npos) recorded = true;
    EXPECT_TRUE(recorded);
    provider.stop();
}

TEST_F(EtwProviderTest, OpenTraceFailureStopsTheSessionAndReportsTheError) {
    ScriptedEtwApi::Script script;
    script.openFailure = 5;
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::RightsDenied);
    EXPECT_TRUE(api_->running().empty());
    EXPECT_EQ(nlohmann::json::parse(s.error().technicalDetail)["U"]["stages"].back()["stage"], "ControlTraceW(STOP)");
}

TEST_F(EtwProviderTest, StartingTwiceIsRejected) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    const auto again = provider.start(context());
    ASSERT_FALSE(again.ok());
    EXPECT_EQ(again.error().code, ErrorCode::InvalidState);
    EXPECT_EQ(api_->callCount("startSession"), 1u);
    provider.stop();
}

// ---- stop -----------------------------------------------------------------------------------------------------

TEST_F(EtwProviderTest, StopQueriesBeforeStoppingJoinsThenClosesAndLeavesNoSession) {
    ScriptedEtwApi::Script script;
    script.stats.eventsLost = 7;
    script.stats.buffersLost = 2;
    script.stats.realTimeBuffersLost = 1;
    makeApi(script);
    DetailedTraceProvider provider(options(adminToken(false)));
    ASSERT_TRUE(provider.start(context()).ok());
    EXPECT_EQ(api_->running().size(), 2u);
    const auto report = provider.stop();
    EXPECT_TRUE(api_->running().empty());                                   // no leftover Ludoris-* session
    // Order: query (lost events) < stop < close.
    const int q = api_->indexOf("querySession:" + detailName());
    const int st = api_->indexOf("stopSession:" + detailName());
    const int cl = api_->indexOf("closeTrace");
    ASSERT_GE(q, 0);
    EXPECT_LT(q, st);
    EXPECT_LT(st, cl);
    // Only our own sessions are ever stopped.
    for (const auto& c : api_->calls())
        if (c.rfind("stopSession:", 0) == 0) EXPECT_TRUE(isLudoris(c.substr(12))) << c;
    EXPECT_EQ(report.detail["lostEvents"], 14);                              // 7 per session
    EXPECT_EQ(report.detail["buffersLost"], 4);
    EXPECT_EQ(report.detail["realTimeBuffersLost"], 2);
    EXPECT_EQ(report.detail["sessions"][detailName()]["lostEvents"], 7);
    EXPECT_EQ(report.detail["cleanup"]["leftover_sessions"].size(), 0u);
    EXPECT_EQ(sink_.eventCount("etw_events_lost"), 1u);
    bool detailReleased = false, kernelReleased = false;
    for (const auto& r : report.released) {
        detailReleased |= r == "etw-session:" + detailName();
        kernelReleased |= r == "etw-session:" + kernelName();
    }
    EXPECT_TRUE(detailReleased && kernelReleased);
    EXPECT_FALSE(report.forced);
}

TEST_F(EtwProviderTest, AlreadyGoneSessionsAreHandledGracefully) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    // Something else (the OS, an operator) stopped the session first.
    EXPECT_TRUE(api_->stopSession(detailName()).ok());
    const auto report = provider.stop();                                     // ERROR_WMI_INSTANCE_NOT_FOUND from our own STOP
    EXPECT_EQ(report.detail["sessions"][detailName()]["stopWin32"], 4201);
    EXPECT_TRUE(api_->running().empty());
    EXPECT_EQ(sink_.eventCount("etw_session_leftover"), 0u);
}

TEST_F(EtwProviderTest, StopIsIdempotentAndTheDestructorCleansUp) {
    makeApi();
    {
        DetailedTraceProvider provider(options(adminToken(false)));
        ASSERT_TRUE(provider.start(context()).ok());
        EXPECT_EQ(api_->running().size(), 2u);
        provider.stop();
        provider.stop();
        EXPECT_EQ(api_->callCount("stopSession:" + detailName()), 1u);
    }
    makeApi();
    {
        DetailedTraceProvider provider(options(userToken()));
        ASSERT_TRUE(provider.start(context()).ok());
        EXPECT_EQ(api_->running().size(), 1u);
    }                                                                        // destroyed without stop()
    EXPECT_TRUE(api_->running().empty());
}

TEST_F(EtwProviderTest, ConsumerThatDoesNotReturnIsReleasedByClosingTheTrace) {
    ScriptedEtwApi::Script script;
    script.ignoreStop = true;
    makeApi(script);
    auto o = options(userToken());
    o.consumerJoinTimeout = 100ms;
    DetailedTraceProvider provider(o);
    ASSERT_TRUE(provider.start(context()).ok());
    const auto started = std::chrono::steady_clock::now();
    const auto report = provider.stop();
    EXPECT_LT(std::chrono::steady_clock::now() - started, 5s);
    EXPECT_GE(api_->callCount("closeTrace"), 1u);
    EXPECT_TRUE(report.detail["cleanup"]["join"].contains(detailName()));
}

TEST_F(EtwProviderTest, ConsumerEndingOnItsOwnIsReportedAsProviderFailure) {
    ScriptedEtwApi::Script script;
    script.processTraceReturnsImmediately = true;
    makeApi(script);
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    for (int i = 0; i < 100 && failureCount() == 0; ++i) std::this_thread::sleep_for(10ms);
    ASSERT_EQ(failureCount(), 1u);
    EXPECT_EQ(failures_[0].first, StopReason::ProviderFailure);
    provider.stop();
}

TEST_F(EtwProviderTest, TheTraceStopsItselfAtTheDurationLimit) {
    makeApi();
    auto o = options(userToken());
    o.maxDuration = 200ms;
    DetailedTraceProvider provider(o);
    ASSERT_TRUE(provider.start(context()).ok());
    for (int i = 0; i < 200 && !api_->running().empty(); ++i) std::this_thread::sleep_for(10ms);
    EXPECT_TRUE(api_->running().empty());                                    // the provider stopped its own session
    EXPECT_EQ(sink_.eventCount("detailed_trace_duration_limit"), 1u);
    const auto report = provider.stop();
    EXPECT_EQ(report.detail["cleanup"]["reason"], "duration_limit");
}

// ---- the whole path with synthetic records ---------------------------------------------------------------------

TEST_F(EtwProviderTest, KernelEventsFlowThroughFilterAndAggregationToSamples) {
    makeApi();
    DetailedTraceProvider provider(options(adminToken(true)));
    ASSERT_TRUE(provider.start(context()).ok());
    const std::string k = kernelName();
    // Thread 11 (the target's) runs 5..25 ms; thread 77 (another process) runs 6..9 ms; a hard fault and a sample for 11; one for 77.
    std::vector<SyntheticRecord> records;
    records.push_back(cswitchRecord(5, 0, 11, 0, kThreadStateWaiting));
    records.push_back(cswitchRecord(6, 1, 77, 0, kThreadStateWaiting));
    records.push_back(hardFaultRecord(7, 11, 4096));
    records.push_back(hardFaultRecord(7, 77, 4096));
    records.push_back(sampleRecord(8, 11));
    records.push_back(sampleRecord(8, 77));
    records.push_back(cswitchRecord(9, 1, 0, 77, kThreadStateWaiting));
    records.push_back(diskIoRecord(10, false, 65536, 3000, 0xAA, 0xBB, 11));
    records.push_back(diskIoRecord(10, false, 65536, 3000, 0xAA, 0xBB, 77));
    records.push_back(fileIoRecord(11, false, 65536, 0xAA, 0xBB, 11, kPid));
    records.push_back(fileIoRecord(11, false, 65536, 0xCC, 0xDD, 77, 555));
    records.push_back(cswitchRecord(25, 0, 0, 11, kThreadStateWaiting));
    for (auto& r : records) api_->deliver(k, r.get());
    // The manifest session also sees the file I/O; with Tier K running it is only cross-checked.
    auto uFile = manifestFileRecord(11, false, 65536, 0xAA, 0xBB, 11, kPid);
    api_->deliver(detailName(), uFile.get());
    const auto report = provider.stop();

    EXPECT_EQ(report.detail["eventsProcessed"], records.size() + 1);
    const auto cpu = sink_.byMetric("etw.thread.total.cpu_ms");
    ASSERT_EQ(cpu.size(), 2u);                                              // threads 11 and 12 (seeded, no CPU)
    for (const auto& s : sink_.samples()) {
        EXPECT_EQ(s.entityId.find("tid:77"), std::string::npos) << s.metricId;       // nothing from other pids
        EXPECT_EQ(s.entityId.find("pid:555"), std::string::npos) << s.metricId;
        if (s.status != MetricStatus::Ok) EXPECT_FALSE(s.value.has_value()) << s.metricId;
    }
    auto totalOf = [&](const std::string& id, const std::string& entity) -> std::optional<double> {
        for (const auto& s : sink_.byMetric(id))
            if (s.entityId == entity && s.status == MetricStatus::Ok) return s.value;
        return std::nullopt;
    };
    ASSERT_TRUE(totalOf("etw.thread.total.cpu_ms", "tid:11"));
    EXPECT_DOUBLE_EQ(*totalOf("etw.thread.total.cpu_ms", "tid:11"), 20.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.thread.total.cpu_ms", "tid:12"), 0.0);               // available family: a true zero
    EXPECT_DOUBLE_EQ(*totalOf("etw.process.total.hard_faults", "pid:100"), 1.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.process.total.cpu_samples", "pid:100"), 1.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.process.total.disk_read_bytes", "pid:100"), 65536.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.process.total.file_io_ops", "pid:100"), 1.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.process.total.file_read_bytes", "pid:100"), 65536.0);
    EXPECT_DOUBLE_EQ(*totalOf("etw.thread.total.disk_read_bytes", "tid:11"), 65536.0);
    // The Tier U copy of the same file I/O is kept only as a cross-check.
    EXPECT_EQ(report.detail["aggregator"]["ioFromManifest"]["fileOps"], 1);
    EXPECT_EQ(report.detail["aggregator"]["ioFromKernel"]["fileOps"], 1);
    EXPECT_EQ(report.detail["aggregator"]["cpuSamples"], 1);
    EXPECT_GT(report.detail["aggregator"]["eventsDroppedNotTarget"].get<int>(), 0);
    // Per-bin rows exist: 5..10 ms is bin 0 (5 ms) ... 20..25 is bin 2.
    bool bin0 = false;
    for (const auto& s : sink_.byMetric("etw.thread.cpu_ms"))
        if (s.entityId == "tid:11" && s.intervalStart.value == msToNs(0) && s.intervalEnd.value == msToNs(10) && s.value == 5.0) bin0 = true;
    EXPECT_TRUE(bin0);
    for (const auto& s : sink_.samples()) {
        EXPECT_EQ(s.source, "etw");
        EXPECT_EQ(s.session, session_);
    }
}

TEST_F(EtwProviderTest, TierUEventsAreFilteredToTheTargetAndAttributed) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    ASSERT_TRUE(provider.start(context()).ok());
    const std::string u = detailName();
    std::vector<SyntheticRecord> records;
    records.push_back(manifestFileRecord(1, false, 1 << 20, 0xA1, 0x51, 11, kPid));            // target read
    records.push_back(manifestDiskRecord(2, false, 1 << 20, 4000, 0xA1, 0x61));                // its disk completion
    records.push_back(manifestFileRecord(3, true, 4096, 0xB2, 0x52, 91, 555));                 // another process
    records.push_back(manifestDiskRecord(4, true, 4096, 100, 0xB2, 0x62));                     // and its disk completion
    records.push_back(manifestThreadRecord(5, true, kPid, 13));                                // new target thread
    records.push_back(manifestThreadRecord(6, true, 555, 92));
    for (auto& r : records) api_->deliver(u, r.get());
    // A kernel-class event on the manifest session is not ours to decode.
    auto stray = cswitchRecord(7, 0, 11, 0, 5);
    api_->deliver(u, stray.get());
    const auto report = provider.stop();
    auto total = [&](const std::string& id, const std::string& entity) -> std::optional<double> {
        for (const auto& s : sink_.byMetric(id))
            if (s.entityId == entity && s.status == MetricStatus::Ok) return s.value;
        return std::nullopt;
    };
    EXPECT_DOUBLE_EQ(total("etw.process.total.file_read_bytes", "pid:100").value_or(-1), double(1 << 20));
    EXPECT_DOUBLE_EQ(total("etw.process.total.disk_read_bytes", "pid:100").value_or(-1), double(1 << 20));
    EXPECT_DOUBLE_EQ(total("etw.process.total.disk_write_bytes", "pid:100").value_or(-1), 0.0);
    EXPECT_DOUBLE_EQ(total("etw.process.total.file_io_ops", "pid:100").value_or(-1), 1.0);
    EXPECT_NEAR(total("etw.process.total.disk_read_latency_ms", "pid:100").value_or(-1), 0.4, 1e-9);   // 4000 ticks x 100 ns
    EXPECT_DOUBLE_EQ(total("etw.thread.total.file_io_ops", "tid:11").value_or(-1), 1.0);
    // Tier K is missing: no scheduler totals exist, only the explicit non-ok marker.
    EXPECT_FALSE(total("etw.process.total.cpu_ms", "pid:100").has_value());
    EXPECT_FALSE(total("etw.thread.total.cpu_ms", "tid:11").has_value());
    EXPECT_FALSE(total("etw.thread.total.disk_read_bytes", "tid:11").has_value());      // manifest disk events name no thread
    for (const auto& s : sink_.samples()) EXPECT_EQ(s.entityId.find("555"), std::string::npos);
    EXPECT_EQ(report.detail["decoders"][u]["decoded"], 6);
    EXPECT_EQ(report.detail["decoders"][u]["ignored"], 1);
    EXPECT_EQ(report.detail["decoders"][u]["schemaErrors"], 0);
}

TEST_F(EtwProviderTest, TheRowBudgetBoundsTheOutput) {
    makeApi();
    auto o = options(adminToken(false));
    o.maxTotalRows = 5;
    DetailedTraceProvider provider(o);
    ASSERT_TRUE(provider.start(context()).ok());
    std::vector<SyntheticRecord> records;
    for (int i = 0; i < 30; ++i) records.push_back(hardFaultRecord(1 + i * 10, 11, 4096));
    for (auto& r : records) api_->deliver(kernelName(), r.get());
    const auto report = provider.stop();
    std::size_t ok = 0;
    for (const auto& s : sink_.samples())
        if (s.status == MetricStatus::Ok) ++ok;
    EXPECT_EQ(ok, 5u);
    EXPECT_GT(report.detail["rowsDroppedByBudget"].get<int>(), 0);
    EXPECT_EQ(sink_.eventCount("etw_row_budget_exhausted"), 1u);
}

TEST_F(EtwProviderTest, UnresolvableSchemasAreReportedAsAnEvent) {
    makeApi();
    DetailedTraceProvider provider(options(adminToken(false)));
    ASSERT_TRUE(provider.start(context()).ok());
    Payload p;
    p.u32(1).u32(2);
    auto bad = classicRecord(kClassThread, 36, 200, msToTicks(1), p);
    api_->deliver(kernelName(), bad.get());
    const auto report = provider.stop();
    EXPECT_EQ(sink_.eventCount("etw_schema_mismatch"), 1u);
    EXPECT_EQ(report.detail["decoders"][kernelName()]["schemaErrors"], 1);
}

TEST_F(EtwProviderTest, VersionsDescribeTheConfigurationAndChosenEvents) {
    makeApi();
    DetailedTraceProvider provider(options(userToken()));
    const auto v = provider.versions();
    EXPECT_EQ(v["provider"], "detailed_etw");
    EXPECT_EQ(v["bin_ms"], 10);
    EXPECT_EQ(v["thread_row_cap"], 64);
    EXPECT_EQ(v["max_duration_s"], 120);
    EXPECT_FALSE(v["decoded_events"].empty());
}

}  // namespace
}  // namespace ludoris::capture::etw
