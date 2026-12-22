#include "../../../src/capture/presentmon/field_map.h"

#include "presentmon_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <random>

namespace ludoris::capture::presentmon {
namespace {

std::vector<std::string> split(const std::string& csv) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : csv) {
        if (c == ',') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

// Documented --v2_metrics header (synthetic fixture, layout from the PresentMon 2.x column documentation).
const std::vector<std::string> kV2Header = split(
    "Application,ProcessID,SwapChainAddress,PresentRuntime,SyncInterval,PresentFlags,AllowsTearing,PresentMode,CPUStartQPC,"
    "FrameTime,CPUBusy,CPUWait,GPULatency,GPUTime,GPUBusy,GPUWait,VideoBusy,DisplayLatency,DisplayedTime,AnimationError,"
    "AnimationTime,ClickToPhotonLatency,AllInputToPhotonLatency");
// Documented --v1_metrics header with --qpc_time (synthetic fixture).
const std::vector<std::string> kV1Header = split(
    "Application,ProcessID,SwapChainAddress,Runtime,SyncInterval,PresentFlags,AllowsTearing,PresentMode,Dropped,QPCTime,"
    "MsInPresentAPI,MsBetweenPresents,MsBetweenDisplayChange,MsRenderPresentLatency,MsUntilDisplayed");

TEST(FieldMapTest, DefaultHeaderIsMappedByName) {
    auto m = buildFieldMap(defaultHeaderColumns());
    ASSERT_TRUE(m.ok()) << m.error().userMessage;
    const FieldMap& f = m.value();
    EXPECT_EQ(f.layout, CsvLayout::Default);
    EXPECT_EQ(f.columnCount, 29u);
    EXPECT_EQ(f.processId, 1);
    EXPECT_EQ(f.swapChain, 2);
    EXPECT_EQ(f.qpcTime, 10);
    EXPECT_EQ(f.betweenPresents, 12);
    EXPECT_EQ(f.betweenDisplayChange, 13);
    EXPECT_EQ(f.untilDisplayed, 16);
    EXPECT_EQ(f.betweenAppStart, 18);
    EXPECT_EQ(f.cpuBusy, 19);
    EXPECT_EQ(f.gpuBusy, 23);
    EXPECT_EQ(f.presentId, 28);
    EXPECT_EQ(f.vidPnSourceId, 6);
    EXPECT_EQ(f.layerIndex, 7);
    EXPECT_EQ(f.frameType, kNoColumn);
}

TEST(FieldMapTest, ColumnOrderDoesNotMatter) {
    auto header = defaultHeaderColumns();
    std::mt19937 rng(7);
    std::shuffle(header.begin(), header.end(), rng);
    auto m = buildFieldMap(header);
    ASSERT_TRUE(m.ok());
    const auto indexOf = [&](const char* name) { return static_cast<int>(std::find(header.begin(), header.end(), name) - header.begin()); };
    EXPECT_EQ(m.value().processId, indexOf("ProcessID"));
    EXPECT_EQ(m.value().presentId, indexOf("PresentId"));
    EXPECT_EQ(m.value().betweenAppStart, indexOf("MsBetweenAppStart"));
}

TEST(FieldMapTest, MatchingIsCaseInsensitiveAndTrimsAByteOrderMark) {
    auto header = defaultHeaderColumns();
    header[0] = "\xEF\xBB\xBF" "Application";
    header[1] = "processid";
    header[28] = "PRESENTID ";
    auto m = buildFieldMap(header);
    ASSERT_TRUE(m.ok()) << m.error().userMessage;
    EXPECT_EQ(m.value().processId, 1);
    EXPECT_EQ(m.value().presentId, 28);
    EXPECT_EQ(m.value().application, 0);
}

TEST(FieldMapTest, V2MetricsLayout) {
    auto m = buildFieldMap(kV2Header);
    ASSERT_TRUE(m.ok()) << m.error().userMessage;
    const FieldMap& f = m.value();
    EXPECT_EQ(f.layout, CsvLayout::V2);
    EXPECT_EQ(f.qpcTime, 8);              // CPUStartQPC
    EXPECT_EQ(f.betweenAppStart, 9);      // FrameTime
    EXPECT_EQ(f.untilDisplayed, 17);      // DisplayLatency
    EXPECT_EQ(f.cpuBusy, 10);
    EXPECT_EQ(f.gpuBusy, 14);
    EXPECT_EQ(f.betweenPresents, kNoColumn);        // domains the layout does not provide stay unavailable
    EXPECT_EQ(f.betweenDisplayChange, kNoColumn);
    EXPECT_FALSE(f.hasPresentId());
}

TEST(FieldMapTest, V1MetricsLayout) {
    auto m = buildFieldMap(kV1Header);
    ASSERT_TRUE(m.ok()) << m.error().userMessage;
    const FieldMap& f = m.value();
    EXPECT_EQ(f.layout, CsvLayout::V1);
    EXPECT_EQ(f.qpcTime, 9);
    EXPECT_EQ(f.betweenPresents, 11);
    EXPECT_EQ(f.betweenDisplayChange, 12);
    EXPECT_EQ(f.untilDisplayed, 14);
    EXPECT_EQ(f.droppedFlag, 8);
    EXPECT_EQ(f.betweenAppStart, kNoColumn);
    EXPECT_EQ(f.cpuBusy, kNoColumn);
}

TEST(FieldMapTest, MissingRequiredColumnNamesIt) {
    auto header = defaultHeaderColumns();
    header.erase(std::find(header.begin(), header.end(), "MsBetweenAppStart"));
    header.erase(std::find(header.begin(), header.end(), "MsUntilDisplayed"));
    auto m = buildFieldMap(header);
    ASSERT_FALSE(m.ok());
    EXPECT_EQ(m.error().code, ErrorCode::SchemaMismatch);
    EXPECT_NE(m.error().userMessage.find("MsBetweenAppStart"), std::string::npos);
    EXPECT_NE(m.error().userMessage.find("MsUntilDisplayed"), std::string::npos);
}

TEST(FieldMapTest, TimeInSecondsInsteadOfQpcIsRejectedWithAHint) {
    auto header = defaultHeaderColumns();
    *std::find(header.begin(), header.end(), "TimeInQPC") = "TimeInSeconds";
    auto m = buildFieldMap(header);
    ASSERT_FALSE(m.ok());
    EXPECT_EQ(m.error().code, ErrorCode::SchemaMismatch);
    EXPECT_NE(m.error().userMessage.find("TimeInQPC"), std::string::npos);
    EXPECT_NE(m.error().userMessage.find("--qpc_time"), std::string::npos);
}

TEST(FieldMapTest, MissingPresentIdInDefaultLayoutIsRejected) {
    auto header = defaultHeaderColumns();
    header.pop_back();   // PresentId
    auto m = buildFieldMap(header);
    ASSERT_FALSE(m.ok());
    EXPECT_NE(m.error().userMessage.find("PresentId"), std::string::npos);
}

TEST(FieldMapTest, UnrecognizedHeaderIsASchemaMismatch) {
    auto m = buildFieldMap({"Name", "Value", "Timestamp"});
    ASSERT_FALSE(m.ok());
    EXPECT_EQ(m.error().code, ErrorCode::SchemaMismatch);
    EXPECT_NE(m.error().technicalDetail.find("Timestamp"), std::string::npos);
}

TEST(FieldMapTest, ExtraColumnsAreReportedButDoNotFail) {
    auto header = defaultHeaderColumns();
    header.push_back("FutureColumn");
    auto m = buildFieldMap(header);
    ASSERT_TRUE(m.ok());
    EXPECT_NE(std::find(m.value().unknownColumns.begin(), m.value().unknownColumns.end(), "FutureColumn"), m.value().unknownColumns.end());
    EXPECT_EQ(m.value().columnCount, 30u);
}

}  // namespace
}  // namespace ludoris::capture::presentmon
