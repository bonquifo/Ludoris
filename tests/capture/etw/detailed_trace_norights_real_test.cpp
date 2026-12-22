// Real ETW, NO rights needed (label capture_real): under a token that is neither elevated nor a Performance Log Users member
// the real StartTraceW is expected to fail with ERROR_ACCESS_DENIED. The provider must record that verbatim, return
// rights_denied, never retry and leave no session behind. The target is this test process (never a game). When the token
// does have rights these tests skip with a message: the rights-gated tests in detailed_trace_rights_real_test.cpp cover that.
#include "../../../src/capture/etw/detailed_trace_provider.h"
#include "../../../src/capture/presentmon/etw_control.h"
#include "../../../src/platform/uuid_gen.h"
#include "etw_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <iostream>

namespace ludoris::capture::etw {
namespace {

using namespace testing;

class EtwNoRightsRealTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto facts = queryTokenFacts();
        ASSERT_TRUE(facts.ok());
        token_ = facts.value();
        if (token_.elevated || token_.performanceLogUsersMember)
            GTEST_SKIP() << "this token has ETW rights (elevated=" << token_.elevated << ", PerformanceLogUsers=" << token_.performanceLogUsersMember
                         << "); the denied path is covered while the token has none";
        clock_ = std::make_unique<SessionClock>(SessionClock::start());
        session_ = newId<SessionTag>();
    }
    ProviderContext context() {
        ProviderContext c;
        c.session = session_;
        c.process.pid = GetCurrentProcessId();                    // this test process, never a game
        c.clock = clock_.get();
        c.sink = &sink_;
        return c;
    }
    static std::vector<std::string> sessions(const char* prefix) {
        auto s = presentmon::listEtwSessions(prefix);
        EXPECT_TRUE(s.ok());
        return s.ok() ? s.value() : std::vector<std::string>{};
    }
    TokenFacts token_;
    std::unique_ptr<SessionClock> clock_;
    SessionId session_;
    EtwSink sink_;
};

TEST_F(EtwNoRightsRealTest, TierUIsDeniedVerbatimWithNoSessionLeftBehind) {
    const auto before = sessions("");
    auto counting = std::make_shared<CountingEtwApi>(makeRealEtwApi());
    DetailedTraceOptions options;
    options.disclosureAccepted = true;
    options.api = counting;                                       // the token is read for real
    DetailedTraceProvider provider(options);
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::RightsDenied);
    const auto detail = nlohmann::json::parse(s.error().technicalDetail);
    std::cout << "[observed] detailed trace start under a non-elevated, non-Performance-Log-Users token: " << detail.dump() << "\n";
    ASSERT_TRUE(detail["U"]["attempted"].get<bool>());
    EXPECT_FALSE(detail["U"]["started"].get<bool>());
    EXPECT_EQ(detail["U"]["stages"][0]["stage"], "StartTraceW");
    EXPECT_EQ(detail["U"]["stages"][0]["win32"], 5);                  // ERROR_ACCESS_DENIED
    EXPECT_EQ(detail["U"]["stages"][0]["text"], "Access is denied.");
    EXPECT_EQ(detail["U"]["stages"][0]["target"], "Ludoris-Detail-" + session_.toString());
    EXPECT_FALSE(detail["K"]["attempted"].get<bool>());               // not elevated: Tier K is not even attempted
    // No retry, nothing opened, nothing to stop.
    EXPECT_EQ(counting->count("startSession"), 1u);
    EXPECT_EQ(counting->count("openTrace"), 0u);
    EXPECT_EQ(counting->count("stopSession"), 0u);
    // stop() after the failed start is safe and idempotent.
    const auto report = provider.stop();
    provider.stop();
    EXPECT_TRUE(report.released.empty());
    EXPECT_TRUE(sink_.samples().empty());
    // No session of ours exists, and every session that was running before still is (we never touch others).
    EXPECT_TRUE(sessions("Ludoris-Detail-").empty());
    EXPECT_TRUE(sessions("Ludoris-Kernel-").empty());
    for (const auto& name : before) {
        const auto after = sessions(name.c_str());
        EXPECT_FALSE(after.empty()) << "a session that was running before disappeared: " << name;
    }
}

TEST_F(EtwNoRightsRealTest, ANonElevatedKernelTierAttemptIsDeniedAndNotRetried) {
    auto counting = std::make_shared<CountingEtwApi>(makeRealEtwApi());
    DetailedTraceOptions options;
    options.disclosureAccepted = true;
    options.api = counting;
    options.attemptKernelTiersRegardlessOfToken = true;           // validation knob: record the exact Tier K / Tier P errors
    DetailedTraceProvider provider(options);
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::RightsDenied);
    const auto detail = nlohmann::json::parse(s.error().technicalDetail);
    std::cout << "[observed] forced Tier K attempt: " << detail["K"].dump() << "\n";
    ASSERT_TRUE(detail["K"]["attempted"].get<bool>());
    EXPECT_FALSE(detail["K"]["started"].get<bool>());
    EXPECT_EQ(detail["K"]["stages"][0]["stage"], "StartTraceW");
    EXPECT_EQ(detail["K"]["stages"][0]["win32"], 5);
    EXPECT_EQ(detail["K"]["stages"][0]["text"], "Access is denied.");
    EXPECT_FALSE(detail["P"]["attempted"].get<bool>());           // P needs a running Tier K
    EXPECT_EQ(counting->count("startSession:Ludoris-Detail"), 1u);
    EXPECT_EQ(counting->count("startSession:Ludoris-Kernel"), 1u);   // exactly once each: no retry
    EXPECT_EQ(counting->count("setSystemFlags"), 0u);
    EXPECT_EQ(counting->count("enablePrivilege"), 0u);
    provider.stop();
    EXPECT_TRUE(sessions("Ludoris-Detail-").empty());
    EXPECT_TRUE(sessions("Ludoris-Kernel-").empty());
}

TEST_F(EtwNoRightsRealTest, DestroyingAProviderThatNeverStartedLeavesNothing) {
    {
        DetailedTraceOptions options;
        options.disclosureAccepted = true;
        DetailedTraceProvider provider(options);
        (void)provider.start(context());
    }
    EXPECT_TRUE(sessions("Ludoris-").empty());
}

TEST_F(EtwNoRightsRealTest, TheDisclosureIsStillRequired) {
    DetailedTraceOptions options;                                  // disclosureAccepted = false
    DetailedTraceProvider provider(options);
    const auto s = provider.start(context());
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.error().code, ErrorCode::InvalidArgument);
}

}  // namespace
}  // namespace ludoris::capture::etw
