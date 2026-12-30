// Replay tests: SYNTHETIC CSV fixtures written to match the documented PresentMon 2.6.1 header flow through
// parser -> field map -> normalizer into a recording sink. Nothing in here is a measurement from a real capture.
#include "../../../src/capture/presentmon/frame_normalizer.h"

#include "presentmon_test_support.h"

#include <gtest/gtest.h>

namespace ludoris::capture::presentmon {
namespace {

using testing::defaultHeaderLine;
using testing::defaultRow;
using testing::RecordingSink;
using testing::testClock;

constexpr std::uint32_t kPid = 4242;

struct Harness {
    RecordingSink sink;
    StreamRegistry registry{10'000'000};
    std::unique_ptr<PresentMonCsvIngest> ingest;

    explicit Harness(std::uint32_t pid = kPid, std::int64_t tolerance = 0) {
        NormalizerConfig c;
        c.session = SessionId{Uuid::parse("11111111-2222-4333-8444-555555555555").value()};
        c.target.pid = pid;
        c.target.creationFiletime = 133'000'000'000'000'000;
        c.target.imageFileId = "vol:file";
        c.clock = testClock();
        c.sink = &sink;
        c.qpcToleranceTicks = tolerance;
        ingest = std::make_unique<PresentMonCsvIngest>(c, registry);
    }
    void feedAll(const std::string& csv) {
        ingest->feed(csv);
        ingest->finish();
    }
};

std::string nsRow(const std::string& qpc, const std::string& presentId, const std::map<std::string, std::string>& extra = {}) {
    std::map<std::string, std::string> o = extra;
    o["TimeInQPC"] = qpc;
    o["PresentId"] = presentId;
    return defaultRow(o);
}

TEST(NormalizerReplayTest, OneRowBecomesThreeDomainsWithIdentityAndElapsedTime) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("2000000", "7", {{"MsBetweenAppStart", "8.0000"}, {"MsBetweenPresents", "8.5000"}, {"MsBetweenDisplayChange", "9.0000"}}));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    const auto pres = h.sink.frames(FrameDomain::AppPresent);
    const auto disp = h.sink.frames(FrameDomain::Displayed);
    ASSERT_EQ(app.size(), 1u);
    ASSERT_EQ(pres.size(), 1u);
    ASSERT_EQ(disp.size(), 1u);
    EXPECT_DOUBLE_EQ(app[0].duration.value, 8.0);
    EXPECT_DOUBLE_EQ(pres[0].duration.value, 8.5);
    EXPECT_DOUBLE_EQ(disp[0].duration.value, 9.0);
    EXPECT_EQ(app[0].qpcTicks, 2'000'000);
    EXPECT_EQ(app[0].elapsed.value, 200'000'000);   // 2e6 ticks at 10 MHz = 200 ms
    EXPECT_EQ(app[0].process.pid, kPid);
    EXPECT_EQ(app[0].process.imageFileId, "vol:file");
    EXPECT_EQ(app[0].swapchainKey, "0x000001f2a3b4c5d0");
    EXPECT_EQ(app[0].providerSequence, 7u);
    EXPECT_EQ(app[0].displayOutcome, DisplayOutcome::Displayed);
    EXPECT_EQ(app[0].frameType, FrameType::Unknown);
    EXPECT_EQ(app[0].session.toString(), "11111111-2222-4333-8444-555555555555");
    ASSERT_TRUE(app[0].cpuBusyMs.has_value());
    EXPECT_DOUBLE_EQ(*app[0].cpuBusyMs, 3.1);
    EXPECT_DOUBLE_EQ(*app[0].gpuBusyMs, 5.0);
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.layout, "default");
    EXPECT_EQ(st.rowsRead, 1u);
    EXPECT_EQ(st.framesAppFrame, 1u);
}

TEST(NormalizerReplayTest, PcLatencyAndHybridPresentAreReadWhenTheirColumnsArePresent) {
    Harness h;
    std::string header = defaultHeaderLine();
    header.erase(header.find_last_not_of("\r\n") + 1);
    const auto row = [](const std::string& qpc, const std::string& id, const std::string& tail) {
        std::string line = nsRow(qpc, id);
        line.erase(line.find_last_not_of("\r\n") + 1);
        return line + tail + "\r\n";
    };
    h.feedAll(header + ",MsPCLatency,HybridPresent\r\n" + row("1000000", "1", ",23.5000,1") + row("1083333", "2", ",NA,0"));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 2u);
    ASSERT_TRUE(app[0].pcLatencyMs);
    EXPECT_DOUBLE_EQ(*app[0].pcLatencyMs, 23.5);
    EXPECT_EQ(app[0].hybridPresent, std::optional<bool>(true));
    EXPECT_FALSE(app[1].pcLatencyMs);  // the game sent no latency event for this frame
    EXPECT_EQ(app[1].hybridPresent, std::optional<bool>(false));
}

TEST(NormalizerReplayTest, WithoutThoseColumnsBothStayUnknown) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1"));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 1u);
    EXPECT_FALSE(app[0].pcLatencyMs);
    EXPECT_FALSE(app[0].hybridPresent);
}

TEST(NormalizerReplayTest, DisplayInstanceRowsCollapseInAppDomainsButNotInDisplayed) {
    Harness h;
    std::string csv = defaultHeaderLine();
    // Present 10 is shown twice (two display instances, different display times), present 11 once.
    csv += nsRow("1000000", "10", {{"MsUntilDisplayed", "3.0000"}, {"MsBetweenDisplayChange", "16.6667"}});
    csv += nsRow("1000000", "10", {{"MsUntilDisplayed", "19.6667"}, {"MsBetweenDisplayChange", "16.6667"}});
    csv += nsRow("1166667", "11", {{"MsUntilDisplayed", "3.0000"}, {"MsBetweenDisplayChange", "16.6667"}});
    h.feedAll(csv);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 2u);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppPresent).size(), 2u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 3u);
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.rowsRead, 3u);
    EXPECT_EQ(st.presentsSeen, 2u);
    EXPECT_EQ(st.duplicateRowsDropped, 0u);   // different display times: legitimate, not duplicates
}

TEST(NormalizerReplayTest, ExactDuplicateRowsAreDroppedAndCounted) {
    Harness h;
    const std::string row = nsRow("1000000", "10", {{"MsUntilDisplayed", "3.0000"}});
    h.feedAll(defaultHeaderLine() + row + row + row);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 1u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 1u);
    EXPECT_EQ(h.ingest->stats().duplicateRowsDropped, 2u);
    EXPECT_EQ(h.sink.eventCount("duplicate_rows_dropped"), 1u);   // reported on the first occurrence
}

TEST(NormalizerReplayTest, EqualDurationsAreNeverDeduplicated) {
    Harness h;
    std::string csv = defaultHeaderLine();
    for (int i = 0; i < 20; ++i)   // identical durations everywhere, distinct presents and times
        csv += nsRow(std::to_string(1'000'000 + i * 83'333), std::to_string(100 + i));
    h.feedAll(csv);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 20u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 20u);
    EXPECT_EQ(h.ingest->stats().duplicateRowsDropped, 0u);
}

TEST(NormalizerReplayTest, DroppedFramesAreDetectedFromNaDisplayFields) {
    Harness h;
    std::string csv = defaultHeaderLine();
    csv += nsRow("1000000", "1");
    csv += nsRow("1083333", "2", {{"MsUntilDisplayed", "NA"}, {"MsBetweenDisplayChange", "NA"}});   // never displayed
    csv += nsRow("1166666", "3");
    h.feedAll(csv);
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 3u);
    EXPECT_EQ(app[0].displayOutcome, DisplayOutcome::Displayed);
    EXPECT_EQ(app[1].displayOutcome, DisplayOutcome::Dropped);
    EXPECT_EQ(app[2].displayOutcome, DisplayOutcome::Displayed);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 2u);   // the dropped present has no displayed sample
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.droppedPresents, 1u);
    EXPECT_EQ(st.naCounts.at("until_displayed"), 1u);
    EXPECT_EQ(st.naCounts.at("between_display_change"), 1u);
}

TEST(NormalizerReplayTest, OnlyOneNaDisplayFieldIsNotADrop) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1", {{"MsUntilDisplayed", "NA"}}));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 1u);
    EXPECT_EQ(app[0].displayOutcome, DisplayOutcome::Unknown);
    EXPECT_EQ(h.ingest->stats().droppedPresents, 0u);
}

TEST(NormalizerReplayTest, NaAndBlankCellsBecomeNulloptNeverZero) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1", {{"MsCPUBusy", "NA"}, {"MsCPUWait", ""}, {"MsGPUBusy", "NA"}, {"MsGPUWait", "NA"}}));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 1u);
    EXPECT_FALSE(app[0].cpuBusyMs.has_value());
    EXPECT_FALSE(app[0].cpuWaitMs.has_value());
    EXPECT_FALSE(app[0].gpuBusyMs.has_value());
    EXPECT_FALSE(app[0].gpuWaitMs.has_value());
    EXPECT_EQ(h.ingest->stats().naCounts.at("cpu_busy"), 1u);
    EXPECT_EQ(h.ingest->stats().naCounts.at("cpu_wait"), 1u);
}

// Found by the first real capture (PresentMon 2.6.1, DXGI flip, --write_display_metadata): PresentId is 0 on EVERY row, so
// it cannot identify a present. Distinct present start times must stay distinct presents, while display instances of one
// present (same PresentId and same present start QPC) still collapse.
TEST(NormalizerReplayTest, AZeroPresentIdOnEveryRowDoesNotMergeDistinctPresents) {
    Harness h;
    std::string csv = defaultHeaderLine();
    for (int i = 1; i <= 50; ++i)
        csv += nsRow(std::to_string(i * 166'000), "0", {{"MsBetweenAppStart", "16.5000"}, {"MsBetweenPresents", "16.6000"}, {"MsBetweenDisplayChange", "16.6667"}});
    h.feedAll(csv);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 50u);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppPresent).size(), 50u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 50u);
    EXPECT_EQ(h.ingest->stats().presentsSeen, 50u);
    EXPECT_EQ(h.ingest->stats().duplicateRowsDropped, 0u);
}

TEST(NormalizerReplayTest, DisplayInstancesOfOnePresentStillCollapseWhenThePresentIdIsZero) {
    Harness h;
    h.feedAll(defaultHeaderLine() +
              nsRow("1000000", "0", {{"MsBetweenAppStart", "8.0000"}, {"MsUntilDisplayed", "10.0000"}, {"MsBetweenDisplayChange", "8.3000"}}) +
              nsRow("1000000", "0", {{"MsBetweenAppStart", "8.0000"}, {"MsUntilDisplayed", "18.3000"}, {"MsBetweenDisplayChange", "8.3000"}}));
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 1u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 2u);
}

TEST(NormalizerReplayTest, SimulationStartMarkerCellsAreCountedAsFactsNeverAsZero) {
    Harness h;
    h.feedAll(defaultHeaderLine() +
              nsRow("1000000", "1", {{"MsBetweenSimulationStart", "NA"}}) +
              nsRow("2000000", "2", {{"MsBetweenSimulationStart", "7.5000"}}) +
              nsRow("3000000", "3", {{"MsBetweenSimulationStart", "0"}}) +
              nsRow("4000000", "4", {{"MsBetweenSimulationStart", ""}}));
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.rowsRead, 4u);
    EXPECT_EQ(st.simulationStartNumeric, 2u);   // 7.5 and 0
    EXPECT_EQ(st.simulationStartNonzero, 1u);   // only 7.5 is evidence of a marker
    EXPECT_EQ(st.naCounts.at("between_simulation_start"), 2u);
    nlohmann::json j = st;
    EXPECT_EQ(j.at("simulation_start_numeric"), 2);
    EXPECT_EQ(j.at("simulation_start_nonzero"), 1);
    // The marker column never changes the frame samples themselves.
    EXPECT_EQ(h.sink.frames(FrameDomain::AppPresent).size(), 4u);
}

TEST(NormalizerReplayTest, MissingFrameTimeEmitsNoAppFrameSampleButKeepsThePresentDomain) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1", {{"MsBetweenAppStart", "NA"}}));
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppFrame).empty());
    EXPECT_EQ(h.sink.frames(FrameDomain::AppPresent).size(), 1u);
    EXPECT_EQ(h.ingest->stats().naCounts.at("between_app_start"), 1u);
}

TEST(NormalizerReplayTest, ZeroCpuGpuValuesAreMissingWhenTheFrameTimeIsZeroOrNa) {
    Harness h;
    std::string csv = defaultHeaderLine();
    // PresentMon writes 0 for CPU values it could not compute. MsBetweenAppStart is 0 here: all four are "not available".
    csv += nsRow("1000000", "1", {{"MsBetweenAppStart", "0.0000"}, {"MsCPUBusy", "0.0000"}, {"MsCPUWait", "0.0000"}, {"MsGPUBusy", "0.0000"}, {"MsGPUWait", "0.0000"}});
    // Same with MsBetweenAppStart NA.
    csv += nsRow("1100000", "2", {{"MsBetweenAppStart", "NA"}, {"MsCPUBusy", "0"}, {"MsGPUBusy", "0"}, {"MsCPUWait", "2.5"}, {"MsGPUWait", "0"}});
    h.feedAll(csv);
    const auto pres = h.sink.frames(FrameDomain::AppPresent);   // the present-domain samples still exist and carry the values
    ASSERT_EQ(pres.size(), 2u);
    EXPECT_FALSE(pres[0].cpuBusyMs.has_value());
    EXPECT_FALSE(pres[0].cpuWaitMs.has_value());
    EXPECT_FALSE(pres[0].gpuBusyMs.has_value());
    EXPECT_FALSE(pres[0].gpuWaitMs.has_value());
    EXPECT_FALSE(pres[1].cpuBusyMs.has_value());
    EXPECT_FALSE(pres[1].gpuBusyMs.has_value());
    EXPECT_FALSE(pres[1].gpuWaitMs.has_value());
    ASSERT_TRUE(pres[1].cpuWaitMs.has_value());   // a real non-zero value is kept
    EXPECT_DOUBLE_EQ(*pres[1].cpuWaitMs, 2.5);
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppFrame).empty());   // zero / NA frame times are not frame times
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.zeroAsMissing, 4u + 3u);
    EXPECT_EQ(st.invalidDurations, 1u);   // the 0.0000 MsBetweenAppStart
}

TEST(NormalizerReplayTest, ZeroGpuBusyWithAValidFrameTimeIsAMeasuredZero) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1", {{"MsGPUBusy", "0.0000"}}));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 1u);
    ASSERT_TRUE(app[0].gpuBusyMs.has_value());
    EXPECT_DOUBLE_EQ(*app[0].gpuBusyMs, 0.0);
    EXPECT_EQ(h.ingest->stats().zeroAsMissing, 0u);
}

TEST(NormalizerReplayTest, OutOfOrderQpcEmitsARegressionEventAndNeverANegativeDuration) {
    Harness h;
    std::string csv = defaultHeaderLine();
    csv += nsRow("2000000", "1");
    csv += nsRow("1500000", "2");   // goes backwards
    csv += nsRow("2100000", "3");
    h.feedAll(csv);
    EXPECT_EQ(h.sink.eventCount("qpc_regression"), 1u);
    EXPECT_EQ(h.ingest->stats().qpcRegressions, 1u);
    for (const auto& f : h.sink.frames()) EXPECT_GT(f.duration.value, 0.0);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 3u);
}

TEST(NormalizerReplayTest, RegressionToleranceAbsorbsSmallJitter) {
    Harness h(kPid, /*tolerance=*/1000);
    h.feedAll(defaultHeaderLine() + nsRow("2000000", "1") + nsRow("1999500", "2") + nsRow("2100000", "3"));
    EXPECT_EQ(h.sink.eventCount("qpc_regression"), 0u);
}

TEST(NormalizerReplayTest, NegativeDurationsAreNotFrameTimes) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1", {{"MsBetweenAppStart", "-4.0000"}, {"MsBetweenPresents", "-1.0000"}}));
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppFrame).empty());
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppPresent).empty());
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 1u);
    EXPECT_EQ(h.ingest->stats().invalidDurations, 2u);
}

TEST(NormalizerReplayTest, TwoSwapChainsAreSeparateStreamsAndNeverSummed) {
    Harness h;
    std::string csv = defaultHeaderLine();
    const std::string chainA = "0x000001F2A3B4C5D0";
    const std::string chainB = "0x000001F2A3B4F7E0";
    for (int i = 0; i < 40; ++i) {
        csv += nsRow(std::to_string(1'000'000 + i * 83'333), std::to_string(i), {{"SwapChainAddress", chainA}});
        if (i % 4 == 0) csv += nsRow(std::to_string(1'000'000 + i * 83'333), std::to_string(i), {{"SwapChainAddress", chainB}});   // same PresentId, other chain
    }
    h.feedAll(csv);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 50u);   // 40 + 10, the shared PresentIds are not collapsed across chains
    const auto streams = h.registry.streams();
    ASSERT_EQ(streams.size(), 2u);
    EXPECT_EQ(streams[0].swapChain, "0x000001f2a3b4c5d0");
    EXPECT_EQ(streams[0].totalPresents, 40u);
    EXPECT_EQ(streams[1].totalPresents, 10u);
    const auto rec = h.registry.recommend();
    EXPECT_EQ(rec.status, RecommendationStatus::Recommended);
    EXPECT_EQ(rec.streamKey.value(), "4242:0x000001f2a3b4c5d0");
}

TEST(NormalizerReplayTest, OtherProcessesAreCountedAndSkipped) {
    Harness h;
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1") + nsRow("1000000", "1", {{"ProcessID", "999"}}));
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 1u);
    EXPECT_EQ(h.ingest->stats().foreignProcessRows, 1u);
}

TEST(NormalizerReplayTest, ZeroTargetPidAcceptsEveryProcess) {
    Harness h(0);
    h.feedAll(defaultHeaderLine() + nsRow("1000000", "1") + nsRow("1000000", "1", {{"ProcessID", "999"}}));
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 2u);
    EXPECT_EQ(app[1].process.pid, 999u);
}

TEST(NormalizerReplayTest, MalformedRowsAreCountedNotEmitted) {
    Harness h;
    std::string csv = defaultHeaderLine();
    csv += "synthetic.exe,4242,0x1\r\n";                                   // too few columns
    csv += nsRow("not-a-number", "1");                                      // QPC unreadable
    csv += nsRow("1000000", "1", {{"MsBetweenAppStart", "fast"}});          // duration unreadable
    csv += nsRow("1000000", "abc");                                         // PresentId unreadable
    csv += nsRow("1000000", "2");                                           // fine
    h.feedAll(csv);
    EXPECT_EQ(h.ingest->stats().parseErrors, 4u);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 1u);
    EXPECT_GE(h.sink.eventCount("csv_parse_error"), 1u);
}

TEST(NormalizerReplayTest, SchemaMismatchStopsInterpretationAndNamesColumns) {
    Harness h;
    auto header = defaultHeaderColumns();
    header.erase(std::find(header.begin(), header.end(), "MsBetweenPresents"));
    h.feedAll(testing::joinCsv(header) + "\r\n" + nsRow("1000000", "1"));
    EXPECT_TRUE(h.ingest->failed());
    const auto st = h.ingest->stats();
    ASSERT_TRUE(st.schemaError.has_value());
    EXPECT_EQ(st.schemaError->code, ErrorCode::SchemaMismatch);
    EXPECT_NE(st.schemaError->userMessage.find("MsBetweenPresents"), std::string::npos);
    EXPECT_TRUE(h.sink.frames().empty());
}

TEST(NormalizerReplayTest, TruncatedFinalRowIsDiscarded) {
    Harness h;
    std::string csv = defaultHeaderLine() + nsRow("1000000", "1");
    std::string cut = nsRow("1100000", "2");
    cut.resize(cut.size() - 7);   // the process died mid-row
    h.feedAll(csv + cut);
    EXPECT_EQ(h.sink.frames(FrameDomain::AppFrame).size(), 1u);
    EXPECT_EQ(h.ingest->stats().discardedTailRecords, 1u);
}

std::string mixedFixture() {
    std::string csv = defaultHeaderLine();
    csv += "\"quoted, name.exe\"" + std::string(",4242,0x000001F2A3B4C5D0,DXGI,0,0,0,0,1,Hardware: Independent Flip,1000000,NA,8.3333,8.3333,0.2,1.5,3.2,999000,8.3333,3.1,0.5,1.0,5.5,5.0,0.2,NA,NA,NA,50\r\n");
    csv += nsRow("1000000", "50", {{"MsUntilDisplayed", "3.2000"}});            // exact duplicate of the first row (quoted name differs only in Application)
    csv += nsRow("1083333", "51", {{"MsUntilDisplayed", "NA"}, {"MsBetweenDisplayChange", "NA"}});
    csv += nsRow("1166666", "52", {{"SwapChainAddress", "0x000001F2A3B4F7E0"}});
    csv += nsRow("1166666", "52", {{"SwapChainAddress", "0x000001F2A3B4F7E0"}, {"MsUntilDisplayed", "20.0000"}});
    csv += nsRow("1100000", "53", {{"MsBetweenAppStart", "0"}, {"MsCPUBusy", "0"}});
    return csv;
}

std::string serialize(const std::vector<FrameSample>& frames) {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& f : frames) j.push_back(f);
    return j.dump();
}

TEST(NormalizerReplayTest, ByteAtATimeStreamingMatchesWholeBufferParsing) {
    const std::string csv = mixedFixture();
    Harness whole;
    whole.feedAll(csv);
    ASSERT_FALSE(whole.sink.frames().empty());
    for (std::size_t piece : {1u, 3u, 17u, 4096u}) {
        Harness streamed;
        for (std::size_t i = 0; i < csv.size(); i += piece) streamed.ingest->feed(std::string_view(csv).substr(i, piece));
        streamed.ingest->finish();
        EXPECT_EQ(serialize(streamed.sink.frames()), serialize(whole.sink.frames())) << "piece size " << piece;
        EXPECT_EQ(nlohmann::json(streamed.ingest->stats()).dump(), nlohmann::json(whole.ingest->stats()).dump()) << "piece size " << piece;
        EXPECT_EQ(streamed.sink.eventCount("duplicate_rows_dropped"), whole.sink.eventCount("duplicate_rows_dropped"));
    }
    const auto st = whole.ingest->stats();
    EXPECT_EQ(st.duplicateRowsDropped, 1u);
    EXPECT_EQ(st.droppedPresents, 1u);
}

TEST(NormalizerReplayTest, FullFixtureWithInstancesDropsAndTwoSwapChains) {
    // Labeled synthetic fixture: chain A renders (30 presents, one displayed twice, one dropped); chain B is a lighter
    // second swap chain (10 presents). Expected counts are derived from the construction below.
    Harness h;
    std::string csv = defaultHeaderLine();
    std::int64_t t = 5'000'000;
    for (int i = 0; i < 30; ++i, t += 83'333) {
        if (i == 5) {
            csv += nsRow(std::to_string(t), std::to_string(i), {{"MsUntilDisplayed", "NA"}, {"MsBetweenDisplayChange", "NA"}});
        } else if (i == 9) {
            csv += nsRow(std::to_string(t), std::to_string(i), {{"MsUntilDisplayed", "3.0000"}});
            csv += nsRow(std::to_string(t), std::to_string(i), {{"MsUntilDisplayed", "19.6667"}});
        } else {
            csv += nsRow(std::to_string(t), std::to_string(i));
        }
        if (i % 3 == 0) csv += nsRow(std::to_string(t), std::to_string(i), {{"SwapChainAddress", "0x000001F2A3B4F7E0"}});
    }
    h.feedAll(csv);
    const auto st = h.ingest->stats();
    EXPECT_EQ(st.presentsSeen, 40u);
    EXPECT_EQ(st.droppedPresents, 1u);
    EXPECT_EQ(st.framesAppFrame, 40u);
    EXPECT_EQ(st.framesAppPresent, 40u);
    // displayed rows: chain A 29 displayed presents + 1 extra instance, chain B 10
    EXPECT_EQ(st.framesDisplayed, 29u + 1u + 10u);
    EXPECT_EQ(st.parseErrors, 0u);
    EXPECT_EQ(h.registry.streams().size(), 2u);
}

// ---- other layouts ----------------------------------------------------------------------------------------------------

TEST(NormalizerReplayTest, V2LayoutProducesAppFrameOnly) {
    // Synthetic --v2_metrics rows: FrameTime is the app_frame domain; the layout has no present or display-change domain.
    const std::string header = "Application,ProcessID,SwapChainAddress,PresentRuntime,SyncInterval,PresentFlags,AllowsTearing,PresentMode,CPUStartQPC,FrameTime,CPUBusy,CPUWait,GPULatency,GPUTime,GPUBusy,GPUWait,VideoBusy,DisplayLatency,DisplayedTime,AnimationError,AnimationTime,ClickToPhotonLatency,AllInputToPhotonLatency\r\n";
    const std::string row1 = "g.exe,4242,0x1A,DXGI,0,0,1,Hardware,1000000,8.3333,3.1,0.5,1.0,5.5,5.0,0.2,0,3.2,8.3,NA,NA,NA,NA\r\n";
    const std::string row2 = "g.exe,4242,0x1A,DXGI,0,0,1,Hardware,1083333,8.3333,3.1,0.5,1.0,5.5,5.0,0.2,0,NA,NA,NA,NA,NA,NA\r\n";
    Harness h;
    h.feedAll(header + row1 + row2);
    EXPECT_EQ(h.ingest->stats().layout, "v2_metrics");
    const auto app = h.sink.frames(FrameDomain::AppFrame);
    ASSERT_EQ(app.size(), 2u);
    EXPECT_EQ(app[0].displayOutcome, DisplayOutcome::Displayed);
    EXPECT_EQ(app[1].displayOutcome, DisplayOutcome::Dropped);   // DisplayLatency NA and no display-change column
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppPresent).empty());
    EXPECT_TRUE(h.sink.frames(FrameDomain::Displayed).empty());
    EXPECT_EQ(app[0].providerSequence, 1u);   // no PresentId column: a row sequence
    EXPECT_EQ(app[1].providerSequence, 2u);
}

TEST(NormalizerReplayTest, V1LayoutUsesTheDroppedFlag) {
    const std::string header = "Application,ProcessID,SwapChainAddress,Runtime,SyncInterval,PresentFlags,AllowsTearing,PresentMode,Dropped,QPCTime,MsInPresentAPI,MsBetweenPresents,MsBetweenDisplayChange,MsRenderPresentLatency,MsUntilDisplayed\r\n";
    const std::string shown = "g.exe,4242,0x1A,DXGI,0,0,1,Hardware,0,1000000,0.2,8.3333,8.3333,1.5,3.2\r\n";
    const std::string lost = "g.exe,4242,0x1A,DXGI,0,0,1,Hardware,1,1083333,0.2,8.3333,0,1.5,0\r\n";
    Harness h;
    h.feedAll(header + shown + lost);
    EXPECT_EQ(h.ingest->stats().layout, "v1_metrics");
    EXPECT_TRUE(h.sink.frames(FrameDomain::AppFrame).empty());
    EXPECT_EQ(h.sink.frames(FrameDomain::AppPresent).size(), 2u);
    EXPECT_EQ(h.sink.frames(FrameDomain::Displayed).size(), 1u);
    const auto pres = h.sink.frames(FrameDomain::AppPresent);
    EXPECT_EQ(pres[1].displayOutcome, DisplayOutcome::Dropped);
    EXPECT_EQ(h.ingest->stats().droppedPresents, 1u);
}

}  // namespace
}  // namespace ludoris::capture::presentmon
