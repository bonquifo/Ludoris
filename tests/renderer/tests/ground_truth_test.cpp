#include "ground_truth.h"

#include "support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

using namespace ludoris::renderer;

namespace {
std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
}  // namespace

TEST(RendererGroundTruth, HeaderMatchesTheSpec) {
    EXPECT_STREQ(kGroundTruthHeader, "frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker");
}

TEST(RendererGroundTruth, RowFormatting) {
    EXPECT_EQ(formatGroundTruthRow({7, 1000, 1010, 2.5, "main", ""}), "7,1000,1010,2.500,main,\n");
    EXPECT_EQ(formatGroundTruthRow({0, 1, 2, 0, "p", "hitch:50;io_start:64MB@5"}), "0,1,2,0.000,p,hitch:50;io_start:64MB@5\n");
}

TEST(RendererGroundTruth, CsvEscaping) {
    EXPECT_EQ(csvEscape("plain"), "plain");
    EXPECT_EQ(csvEscape("a,b"), "\"a,b\"");
    EXPECT_EQ(csvEscape("say \"hi\""), "\"say \"\"hi\"\"\"");
    EXPECT_EQ(csvEscape("line\nbreak"), "\"line\nbreak\"");
}

TEST(RendererGroundTruth, WritesHeaderImmediatelyAndRowsOnFlush) {
    ludoris::testing::TempDir dir("gt");
    const auto path = dir / L"gt.csv";
    GroundTruthWriter w;
    ASSERT_TRUE(w.open(path, 1000));
    EXPECT_EQ(slurp(path), std::string(kGroundTruthHeader) + "\n");  // a killed renderer still leaves a valid header

    w.append({0, 10, 11, 0.0, "main", ""});
    w.flushIfDue(500);  // half a second: not due yet
    EXPECT_EQ(slurp(path), std::string(kGroundTruthHeader) + "\n");
    w.flushIfDue(1500);  // a second after the open-time flush
    EXPECT_EQ(slurp(path), std::string(kGroundTruthHeader) + "\n0,10,11,0.000,main,\n");

    w.append({1, 20, 21, 1.25, "main", "hitch:50"});
    EXPECT_TRUE(w.close());
    EXPECT_EQ(slurp(path), std::string(kGroundTruthHeader) + "\n0,10,11,0.000,main,\n1,20,21,1.250,main,hitch:50\n");
    EXPECT_EQ(w.rowsWritten(), 2);
}

TEST(RendererGroundTruth, OpenFailureIsReported) {
    GroundTruthWriter w;
    EXPECT_FALSE(w.open(L"C:\\definitely\\missing\\dir\\gt.csv", 1000));
    EXPECT_TRUE(w.failed());
    w.append({0, 1, 2, 0, "x", ""});  // must be harmless
    EXPECT_FALSE(w.close());
}
