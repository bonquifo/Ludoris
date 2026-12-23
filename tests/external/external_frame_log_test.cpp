// External frame-log reader tests. Every input is synthetic: generated here or written inline. No file is read, no
// process is started. Behaviour is verified against the documented column semantics, not against a real log.
#include "analysis/external/external_frame_log.h"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ludoris;
using namespace ludoris::analysis::external;

namespace {

using Row = std::map<std::string, std::string>;
using Header = std::vector<std::string>;

std::string join(const std::vector<std::string>& cells) {
    std::string out;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) out += ',';
        out += cells[i];
    }
    return out;
}

// Header line plus one line per row; a column missing from a row is written as NA.
std::string makeCsv(const Header& header, const std::vector<Row>& rows, const std::string& eol = "\r\n") {
    std::string out = join(header) + eol;
    for (const Row& row : rows) {
        std::vector<std::string> cells;
        for (const auto& name : header) {
            const auto it = row.find(name);
            cells.push_back(it == row.end() ? "NA" : it->second);
        }
        out += join(cells) + eol;
    }
    return out;
}

const Header& defaultHeader() {
    static const Header h = {"Application", "ProcessID", "SwapChainAddress", "PresentRuntime", "SyncInterval", "PresentFlags",
                             "VidPnSourceId", "LayerIndex", "AllowsTearing", "PresentMode", "TimeInQPC",
                             "MsBetweenSimulationStart", "MsBetweenPresents", "MsBetweenDisplayChange", "MsInPresentAPI",
                             "MsRenderPresentLatency", "MsUntilDisplayed", "CPUStartQPC", "MsBetweenAppStart", "MsCPUBusy",
                             "MsCPUWait", "MsGPULatency", "MsGPUTime", "MsGPUBusy", "MsGPUWait", "MsAnimationError",
                             "AnimationTime", "MsFlipDelay", "PresentId"};
    return h;
}

struct Pm {
    std::string pid = "100";
    std::string chain = "0x000001";
    std::string presentId = "1";
    std::string qpc = "1000";
    std::string present = "16.5";
    std::string display = "16.6";
    std::string until = "30.0";
    std::string appStart = "16.4";
    std::string app = "game.exe";
};

Row pm(const Pm& p) {
    return {{"Application", p.app},          {"ProcessID", p.pid},
            {"SwapChainAddress", p.chain},   {"PresentRuntime", "DXGI"},
            {"VidPnSourceId", "0"},          {"LayerIndex", "0"},
            {"TimeInQPC", p.qpc},            {"MsBetweenPresents", p.present},
            {"MsBetweenDisplayChange", p.display}, {"MsUntilDisplayed", p.until},
            {"MsBetweenAppStart", p.appStart}, {"PresentId", p.presentId}};
}

std::string pmCsv(const std::vector<Pm>& rows, const std::string& eol = "\r\n") {
    std::vector<Row> r;
    for (const auto& p : rows) r.push_back(pm(p));
    return makeCsv(defaultHeader(), r, eol);
}

ExternalFrameLog parseOk(const std::string& text, const ParseLimits& limits = {}, const ParseOptions& options = {}) {
    auto r = parseExternalFrameLog(std::string_view(text), limits, options);
    EXPECT_TRUE(r.ok()) << (r.ok() ? "" : r.error().userMessage);
    if (!r.ok()) return {};
    return r.value();
}

const Header& frameViewHeader() {
    static const Header h = {"Application", "GPU", "CPU", "Resolution", "Runtime", "AllowsTearing", "ProcessID",
                             "SwapChainAddress", "SyncInterval", "PresentFlags", "PresentMode", "Dropped", "TimeInSeconds",
                             "MsBetweenPresents", "MsBetweenDisplayChange", "MsInPresentAPI", "MsRenderPresentLatency",
                             "MsUntilDisplayed", "Render Queue Depth", "MsPCLatency", "Frame Gen Multiplier",
                             "GPU0Clk(MHz)", "GPU0Util(%)", "GPU0Temp(C)", "NV Pwr(W) (API)", "CPUClk(MHz)", "CPUUtil(%)",
                             "CPUCoreUtil%[0]", "CPUCoreUtil%[1]", "Battery Percentage", "MysteryColumn"};
    return h;
}

struct Fv {
    std::string app = "game.exe";
    std::string pid = "4242";
    std::string chain = "0x0000ABCD";
    std::string dropped = "0";
    std::string time = "0.001";
    std::string present = "16.6";
    std::string display = "16.7";
    std::string until = "30.0";
    std::string pcl = "NA";
};

Row fv(const Fv& f) {
    return {{"Application", f.app},
            {"GPU", "Synthetic GPU 1"},
            {"CPU", "Synthetic CPU 1"},
            {"Resolution", "2560x1440"},
            {"Runtime", "DXGI"},
            {"ProcessID", f.pid},
            {"SwapChainAddress", f.chain},
            {"Dropped", f.dropped},
            {"TimeInSeconds", f.time},
            {"MsBetweenPresents", f.present},
            {"MsBetweenDisplayChange", f.display},
            {"MsUntilDisplayed", f.until},
            {"MsPCLatency", f.pcl},
            {"GPU0Clk(MHz)", "2500"},
            {"MysteryColumn", "x"}};
}

std::string fvCsv(const std::vector<Fv>& rows, const std::string& eol = "\r\n") {
    std::vector<Row> r;
    for (const auto& f : rows) r.push_back(fv(f));
    return makeCsv(frameViewHeader(), r, eol);
}

std::string utf16le(const std::string& ascii, bool bom) {
    std::string out;
    if (bom) out += std::string("\xFF\xFE", 2);
    for (const char c : ascii) {
        out.push_back(c);
        out.push_back('\0');
    }
    return out;
}

void expectNoPrivateText(const std::string& text) {
    EXPECT_EQ(text.find("alice"), std::string::npos) << text;
    EXPECT_EQ(text.find("Users"), std::string::npos) << text;
    EXPECT_EQ(text.find("C:\\"), std::string::npos) << text;
    EXPECT_EQ(text.find("C:/"), std::string::npos) << text;
    EXPECT_EQ(text.find("secret"), std::string::npos) << text;
}

}  // namespace

// ---- layouts ---------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, PresentMonDefaultLayoutReadsAllThreeDomains) {
    const auto log = parseOk(pmCsv({{.presentId = "1", .qpc = "1000", .present = "16.5", .display = "16.6", .appStart = "16.4"},
                                    {.presentId = "2", .qpc = "2000", .present = "16.7", .display = "16.7", .appStart = "16.8"},
                                    {.presentId = "3", .qpc = "3000", .present = "16.8", .display = "16.9", .appStart = "17.0"}}));
    EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV2Default);
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.key.processId, 100u);
    EXPECT_EQ(s.key.swapChainAddress, 1u);
    EXPECT_EQ(s.application, "game.exe");
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{16.5, 16.7, 16.8}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{16.6, 16.7, 16.9}));
    EXPECT_EQ(s.appFrame.valuesMs, (std::vector<double>{16.4, 16.8, 17.0}));
    EXPECT_EQ(s.appPresent.timeQpc, (std::vector<std::int64_t>{1000, 2000, 3000}));
    EXPECT_TRUE(s.appPresent.timeSeconds.empty());
    EXPECT_TRUE(s.pcLatency.empty());
    EXPECT_TRUE(log.columns.appFrame && log.columns.appPresent && log.columns.displayed && log.columns.presentId);
    EXPECT_FALSE(log.columns.pcLatency);
    EXPECT_EQ(log.report.rowsRead, 3u);
    EXPECT_EQ(log.report.rowsAccepted, 3u);
    EXPECT_EQ(log.report.parseErrors, 0u);
    EXPECT_EQ(log.metadata.runtime.value_or(""), "DXGI");
}

TEST(ExternalFrameLog, HeaderReorderingAndCaseInsensitiveNames) {
    const Header header = {"presentid", "MSBETWEENPRESENTS", "swapchainaddress", "processid", "msbetweendisplaychange",
                           "MsUntilDisplayed"};
    std::vector<Row> rows = {
        {{"presentid", "1"}, {"MSBETWEENPRESENTS", "10.5"}, {"swapchainaddress", "0xF"}, {"processid", "7"},
         {"msbetweendisplaychange", "10.25"}, {"MsUntilDisplayed", "5"}},
        {{"presentid", "2"}, {"MSBETWEENPRESENTS", "11.5"}, {"swapchainaddress", "0xF"}, {"processid", "7"},
         {"msbetweendisplaychange", "11.25"}, {"MsUntilDisplayed", "5"}}};
    const auto log = parseOk(makeCsv(header, rows, "\n"));
    EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV2Default);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].key.swapChainAddress, 15u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{10.5, 11.5}));
    EXPECT_EQ(log.series[0].displayed.valuesMs, (std::vector<double>{10.25, 11.25}));
    EXPECT_FALSE(log.columns.appFrame);
    EXPECT_TRUE(log.series[0].appFrame.empty());
}

TEST(ExternalFrameLog, SwapChainHexAndDecimalAreTheSameStream) {
    const Header header = {"ProcessID", "SwapChainAddress", "MsBetweenPresents"};
    const auto log = parseOk(makeCsv(header, {{{"ProcessID", "1"}, {"SwapChainAddress", "0x0A"}, {"MsBetweenPresents", "5"}},
                                              {{"ProcessID", "1"}, {"SwapChainAddress", "10"}, {"MsBetweenPresents", "6"}}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs.size(), 2u);
}

TEST(ExternalFrameLog, PresentMonV1Layout) {
    const Header header = {"Application", "ProcessID", "SwapChainAddress", "Runtime", "SyncInterval", "PresentFlags",
                           "AllowsTearing", "PresentMode", "Dropped", "QPCTime", "msBetweenPresents",
                           "msBetweenDisplayChange", "msInPresentAPI", "msUntilRenderComplete", "msUntilDisplayed"};
    auto row = [](const char* dropped, const char* qpc, const char* present, const char* display) {
        return Row{{"Application", "a.exe"}, {"ProcessID", "9"}, {"SwapChainAddress", "0x1"}, {"Runtime", "DXGI"},
                   {"Dropped", dropped},     {"QPCTime", qpc},   {"msBetweenPresents", present},
                   {"msBetweenDisplayChange", display}, {"msUntilDisplayed", "3"}};
    };
    const auto log = parseOk(makeCsv(header, {row("0", "100", "8.0", "8.1"), row("1", "200", "8.5", "8.6"), row("0", "300", "9.0", "9.1")}));
    EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV1);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{8.0, 8.5, 9.0}));
    EXPECT_EQ(log.series[0].displayed.valuesMs, (std::vector<double>{8.1, 9.1}));
    EXPECT_EQ(log.series[0].appPresent.timeQpc, (std::vector<std::int64_t>{100, 200, 300}));
    EXPECT_TRUE(log.series[0].appFrame.empty());
    EXPECT_FALSE(log.columns.appFrame);
    EXPECT_EQ(log.report.droppedRows, 1u);
    EXPECT_EQ(log.series[0].droppedPresents, 1u);
}

TEST(ExternalFrameLog, PresentMonV2MetricsLayout) {
    const Header header = {"Application", "ProcessID", "SwapChainAddress", "PresentRuntime", "SyncInterval", "PresentFlags",
                           "AllowsTearing", "PresentMode", "FrameType", "CPUStartQPC", "FrameTime", "CPUBusy", "CPUWait",
                           "GPULatency", "GPUTime", "GPUBusy", "GPUWait", "DisplayLatency", "DisplayedTime"};
    auto row = [](const char* qpc, const char* frameTime, const char* latency) {
        return Row{{"Application", "b.exe"}, {"ProcessID", "5"}, {"SwapChainAddress", "0x2"}, {"PresentRuntime", "DXGI"},
                   {"CPUStartQPC", qpc}, {"FrameTime", frameTime}, {"DisplayLatency", latency}};
    };
    const auto log = parseOk(makeCsv(header, {row("10", "6.9", "2.0"), row("20", "7.1", "NA")}));
    EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV2Metrics);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appFrame.valuesMs, (std::vector<double>{6.9, 7.1}));
    EXPECT_EQ(log.series[0].appFrame.timeQpc, (std::vector<std::int64_t>{10, 20}));
    EXPECT_TRUE(log.series[0].appPresent.empty());
    EXPECT_TRUE(log.series[0].displayed.empty());
    EXPECT_FALSE(log.columns.appPresent);
    EXPECT_FALSE(log.columns.displayed);
    EXPECT_TRUE(log.columns.appFrame);
    EXPECT_EQ(log.series[0].droppedPresents, 1u);
}

TEST(ExternalFrameLog, FrameViewLogExcludesDroppedFromDisplayedAndKeepsPcLatency) {
    const auto log = parseOk(fvCsv({{.time = "0.001", .present = "16.6", .display = "16.7", .pcl = "12.3"},
                                    {.dropped = "1", .time = "0.018", .present = "16.7", .display = "16.9", .until = "0", .pcl = "NA"},
                                    {.time = "0.035", .present = "16.5", .display = "16.6", .pcl = "NA"}}));
    EXPECT_EQ(log.format, ExternalLogFormat::FrameView);
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{16.6, 16.7, 16.5}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{16.7, 16.6}));
    EXPECT_EQ(s.pcLatency.valuesMs, (std::vector<double>{12.3}));
    EXPECT_EQ(s.pcLatency.timeSeconds, (std::vector<double>{0.001}));
    EXPECT_EQ(s.appPresent.timeSeconds, (std::vector<double>{0.001, 0.018, 0.035}));
    EXPECT_TRUE(s.appPresent.timeQpc.empty());
    EXPECT_TRUE(s.appFrame.empty());
    EXPECT_FALSE(log.columns.appFrame);
    EXPECT_TRUE(log.columns.pcLatency && log.columns.dropped && log.columns.timeSeconds);
    EXPECT_EQ(log.report.droppedRows, 1u);
    EXPECT_EQ(s.droppedPresents, 1u);
    EXPECT_EQ(log.report.naCells.at("MsPCLatency"), 2u);
    EXPECT_EQ(log.metadata.gpu.value_or(""), "Synthetic GPU 1");
    EXPECT_EQ(log.metadata.cpu.value_or(""), "Synthetic CPU 1");
    EXPECT_EQ(log.metadata.resolution.value_or(""), "2560x1440");
    EXPECT_EQ(log.metadata.runtime.value_or(""), "DXGI");
    // 8 documented per-frame columns and 9 sampled sensor columns are recognized and ignored; one column is unknown.
    EXPECT_EQ(log.report.knownIgnoredColumns, 17u);
    EXPECT_EQ(log.report.unknownColumnCount, 1u);
    ASSERT_EQ(log.report.unknownColumns.size(), 1u);
    EXPECT_EQ(log.report.unknownColumns[0], "MysteryColumn");
}

TEST(ExternalFrameLog, FrameViewTimestampsRegressionsAndMissingTimestamp) {
    const auto log = parseOk(fvCsv({{.time = "0.100"}, {.time = "0.050", .present = "17"}, {.time = "NA", .present = "18"}, {.time = "0.200", .present = "19"}}));
    ASSERT_EQ(log.series.size(), 1u);
    const auto& t = log.series[0].appPresent.timeSeconds;
    ASSERT_EQ(t.size(), 4u);
    EXPECT_TRUE(std::isnan(t[2]));   // a missing timestamp is never 0
    EXPECT_EQ(t[3], 0.2);
    EXPECT_EQ(log.series[0].timestampRegressions, 1u);
    EXPECT_EQ(log.report.timestampRegressions, 1u);
    EXPECT_EQ(log.report.naCells.at("TimeInSeconds"), 1u);
}

// ---- missing and invalid values ----------------------------------------------------------------------------------------

TEST(ExternalFrameLog, NaCellsAreMissingNeverZero) {
    const auto log = parseOk(pmCsv({{.presentId = "1", .present = "NA", .display = "NA", .until = "NA", .appStart = "NA"},
                                    {.presentId = "2", .present = "", .display = "16.0", .appStart = "na"},
                                    {.presentId = "3", .present = "16.0", .display = "16.0", .appStart = "16.0"}}));
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{16.0}));
    EXPECT_EQ(s.appFrame.valuesMs, (std::vector<double>{16.0}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{16.0, 16.0}));
    EXPECT_EQ(log.report.naCells.at("MsBetweenPresents"), 2u);
    EXPECT_EQ(log.report.naCells.at("MsBetweenAppStart"), 2u);
    EXPECT_EQ(log.report.naCells.at("MsUntilDisplayed"), 1u);
    EXPECT_EQ(log.report.invalidDurations, 0u);
    for (const double v : s.appPresent.valuesMs) EXPECT_GT(v, 0.0);
    // The first present was never displayed: NA until-displayed.
    EXPECT_EQ(s.droppedPresents, 1u);
}

TEST(ExternalFrameLog, ZeroNegativeAndNonFiniteDurationsAreExcludedAndCounted) {
    const auto log = parseOk(pmCsv({{.presentId = "1", .present = "0", .display = "-1.5", .appStart = "NaN"},
                                    {.presentId = "2", .present = "inf", .display = "-inf", .appStart = "0.0"},
                                    {.presentId = "3", .present = "1e999", .display = "nan", .appStart = "-3"},
                                    {.presentId = "4", .present = "-0.0", .display = "0", .appStart = "+5.5"},
                                    {.presentId = "5", .present = "12.5", .display = "12.5", .appStart = "12.5"}}));
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{12.5}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{12.5}));
    EXPECT_EQ(s.appFrame.valuesMs, (std::vector<double>{5.5, 12.5}));
    EXPECT_EQ(log.report.invalidDurationsByColumn.at("MsBetweenPresents"), 4u);
    EXPECT_EQ(log.report.invalidDurationsByColumn.at("MsBetweenDisplayChange"), 4u);
    EXPECT_EQ(log.report.invalidDurationsByColumn.at("MsBetweenAppStart"), 3u);
    EXPECT_EQ(log.report.invalidDurations, 11u);
    for (const double v : s.appPresent.valuesMs) EXPECT_TRUE(std::isfinite(v) && v > 0.0);
}

TEST(ExternalFrameLog, UnreadableNumbersAreCountedAndIgnored) {
    const auto log = parseOk(pmCsv({{.presentId = "1", .present = "abc", .display = "1;5"},
                                    {.presentId = "2", .present = "16.5", .display = "16.5"}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{16.5}));
    EXPECT_GE(log.report.unreadableCells, 1u);
    EXPECT_EQ(log.report.invalidDurations, 0u);
}

TEST(ExternalFrameLog, DefaultModeDroppedPresentIsNotDisplayedButStillAnAppFrame) {
    const auto log = parseOk(pmCsv({{.presentId = "1", .present = "16.0", .display = "NA", .until = "NA", .appStart = "16.1"},
                                    {.presentId = "2", .present = "17.0", .display = "17.0", .until = "20", .appStart = "17.1"}}));
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{16.0, 17.0}));
    EXPECT_EQ(s.appFrame.valuesMs, (std::vector<double>{16.1, 17.1}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{17.0}));
    EXPECT_EQ(s.droppedPresents, 1u);
    EXPECT_EQ(s.presents, 2u);
    EXPECT_EQ(log.report.droppedRows, 1u);
}

// ---- collapse, duplicates, streams -----------------------------------------------------------------------------------------

TEST(ExternalFrameLog, DisplayInstanceRowsCollapseForAppDomainsButAllCountForDisplayed) {
    // One present displayed three times (three rows, one PresentId), then an ordinary present.
    const auto log = parseOk(pmCsv({{.presentId = "7", .present = "16.0", .display = "16.0", .until = "10", .appStart = "15.0"},
                                    {.presentId = "7", .present = "99.0", .display = "8.0", .until = "26", .appStart = "99.0"},
                                    {.presentId = "7", .present = "98.0", .display = "8.5", .until = "34.5", .appStart = "98.0"},
                                    {.presentId = "8", .present = "17.0", .display = "17.0", .until = "12", .appStart = "16.5"}}));
    ASSERT_EQ(log.series.size(), 1u);
    const auto& s = log.series[0];
    EXPECT_EQ(s.appPresent.valuesMs, (std::vector<double>{16.0, 17.0}));   // first row of the present is used
    EXPECT_EQ(s.appFrame.valuesMs, (std::vector<double>{15.0, 16.5}));
    EXPECT_EQ(s.displayed.valuesMs, (std::vector<double>{16.0, 8.0, 8.5, 17.0}));
    EXPECT_EQ(s.presents, 2u);
    EXPECT_EQ(s.rows, 4u);
    EXPECT_EQ(log.report.collapsedDisplayInstanceRows, 2u);
    EXPECT_EQ(log.report.duplicateRows, 0u);
}

// Real PresentMon 2.x output has PresentId 0 on every row. It once collapsed a whole capture into one present.
TEST(ExternalFrameLog, AZeroPresentIdOnEveryRowDoesNotMergeOrDropDistinctPresents) {
    const auto log = parseOk(pmCsv({{.presentId = "0", .qpc = "1000", .present = "16.0", .display = "16.0", .until = "10", .appStart = "15.0"},
                                    {.presentId = "0", .qpc = "2000", .present = "16.0", .display = "16.0", .until = "10", .appStart = "15.0"},
                                    {.presentId = "0", .qpc = "3000", .present = "16.0", .display = "16.0", .until = "10", .appStart = "15.0"}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs.size(), 3u);
    EXPECT_EQ(log.series[0].appFrame.valuesMs.size(), 3u);
    EXPECT_EQ(log.series[0].presents, 3u);
    EXPECT_EQ(log.report.duplicateRows, 0u);
    EXPECT_EQ(log.report.collapsedDisplayInstanceRows, 0u);
}

TEST(ExternalFrameLog, DisplayInstancesStillCollapseByStartTimeWhenThePresentIdIsZero) {
    const auto log = parseOk(pmCsv({{.presentId = "0", .qpc = "1000", .present = "16.0", .display = "16.0", .until = "10"},
                                    {.presentId = "0", .qpc = "1000", .present = "99.0", .display = "8.0", .until = "26"},
                                    {.presentId = "0", .qpc = "2000", .present = "17.0", .display = "17.0", .until = "12"}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{16.0, 17.0}));
    EXPECT_EQ(log.series[0].displayed.valuesMs, (std::vector<double>{16.0, 8.0, 17.0}));
    EXPECT_EQ(log.report.collapsedDisplayInstanceRows, 1u);
}

TEST(ExternalFrameLog, SamePresentIdOnDifferentSwapChainsIsNotCollapsed) {
    const auto log = parseOk(pmCsv({{.chain = "0xA", .presentId = "5", .present = "10"},
                                    {.chain = "0xB", .presentId = "5", .present = "20"}}));
    ASSERT_EQ(log.series.size(), 2u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{10}));
    EXPECT_EQ(log.series[1].appPresent.valuesMs, (std::vector<double>{20}));
    EXPECT_EQ(log.report.collapsedDisplayInstanceRows, 0u);
}

TEST(ExternalFrameLog, ExactDuplicateRowsAreDroppedButEqualDurationsAreNot) {
    const Pm same{.presentId = "3", .present = "16.0", .display = "16.0", .until = "10"};
    const auto log = parseOk(pmCsv({same, same,
                                    {.presentId = "4", .qpc = "2000", .present = "16.0", .display = "16.0", .until = "10"},
                                    {.presentId = "5", .qpc = "3000", .present = "16.0", .display = "16.0", .until = "10"}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.report.duplicateRows, 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs.size(), 3u);   // equal durations are legitimate
    EXPECT_EQ(log.series[0].displayed.valuesMs.size(), 3u);
}

TEST(ExternalFrameLog, FrameViewDuplicateRowsAreDropped) {
    const Fv row{.time = "0.5", .present = "16.0", .display = "16.0"};
    const auto log = parseOk(fvCsv({row, row, {.time = "0.6", .present = "16.0", .display = "16.0"}}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.report.duplicateRows, 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs.size(), 2u);
}

TEST(ExternalFrameLog, MultipleSwapChainsAndProcessesAreSeparateStreams) {
    const auto log = parseOk(pmCsv({{.pid = "200", .chain = "0xC", .presentId = "1", .present = "30"},
                                    {.pid = "100", .chain = "0xB", .presentId = "1", .present = "20"},
                                    {.pid = "100", .chain = "0xA", .presentId = "1", .present = "10"},
                                    {.pid = "100", .chain = "0xA", .presentId = "2", .present = "11"}}));
    ASSERT_EQ(log.series.size(), 3u);
    EXPECT_EQ(log.report.streams, 3u);
    EXPECT_EQ(log.series[0].key.processId, 100u);   // ordered by (process, swap chain)
    EXPECT_EQ(log.series[0].key.swapChainAddress, 10u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{10, 11}));
    EXPECT_EQ(log.series[1].key.swapChainAddress, 11u);
    EXPECT_EQ(log.series[2].key.processId, 200u);
}

TEST(ExternalFrameLog, TargetProcessFilterCountsOtherProcessRows) {
    ParseOptions opt;
    opt.targetProcessId = 100;
    const auto log = parseOk(pmCsv({{.pid = "200", .chain = "0xC", .presentId = "1"},
                                    {.pid = "100", .chain = "0xA", .presentId = "1"},
                                    {.pid = "300", .chain = "0xD", .presentId = "1"}}),
                             {}, opt);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].key.processId, 100u);
    EXPECT_EQ(log.report.otherProcessRows, 2u);
    EXPECT_EQ(log.report.rowsAccepted, 1u);
    EXPECT_EQ(log.report.rowsRead, 3u);
}

// ---- encoding and CSV details -----------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, QuotedCellsAndLineEndings) {
    const std::string text = makeCsv(defaultHeader(), {pm({.presentId = "1", .app = "\"Game, The \"\"Best\"\" Edition.exe\""}),
                                                       pm({.presentId = "2", .present = "\"17.5\""}),
                                                       pm({.presentId = "3", .app = "\"multi\r\nline.exe\""})},
                                     "\n");
    const auto log = parseOk(text);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].application, "Game, The \"Best\" Edition.exe");
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{16.5, 17.5, 16.5}));
    EXPECT_EQ(log.report.parseErrors, 0u);
    const auto crlf = parseOk(pmCsv({{.presentId = "1"}, {.presentId = "2"}}, "\r\n"));
    const auto lf = parseOk(pmCsv({{.presentId = "1"}, {.presentId = "2"}}, "\n"));
    EXPECT_EQ(crlf.series[0].appPresent.valuesMs, lf.series[0].appPresent.valuesMs);
}

TEST(ExternalFrameLog, Utf8BomIsAccepted) {
    const auto log = parseOk(std::string("\xEF\xBB\xBF") + pmCsv({{.presentId = "1"}}));
    EXPECT_TRUE(log.report.utf8BomSeen);
    EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV2Default);
    ASSERT_EQ(log.series.size(), 1u);
}

TEST(ExternalFrameLog, Utf16IsRejectedWithAClearError) {
    const std::string csv = pmCsv({{.presentId = "1"}});
    for (const std::string& bytes : {utf16le(csv, true), utf16le(csv, false), std::string("\xFE\xFF\0A\0B", 6)}) {
        const auto r = parseExternalFrameLog(std::string_view(bytes));
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.error().code, ErrorCode::UnsupportedFormat);
        EXPECT_NE(r.error().userMessage.find("UTF-16"), std::string::npos);
        EXPECT_FALSE(r.error().remediation.empty());
    }
}

TEST(ExternalFrameLog, StreamAndStringViewEntryPointsAgreeAcrossChunkBoundaries) {
    std::vector<Pm> rows;
    for (int i = 0; i < 3000; ++i) {
        Pm p;
        p.presentId = std::to_string(i + 1);
        p.qpc = std::to_string(1000 + i);
        p.present = std::to_string(10 + i % 7) + ".25";
        p.display = p.present;
        rows.push_back(p);
    }
    const std::string text = pmCsv(rows);
    ASSERT_GT(text.size(), 200000u);   // several 64 KiB read chunks
    const auto a = parseOk(text);
    std::istringstream in(text);
    const auto b = parseExternalFrameLog(in);
    ASSERT_TRUE(b.ok());
    ASSERT_EQ(a.series.size(), 1u);
    ASSERT_EQ(a.series[0].appPresent.size(), 3000u);
    EXPECT_EQ(a.series[0].appPresent.valuesMs, b.value().series[0].appPresent.valuesMs);
    for (int i = 0; i < 3000; ++i) {
        ASSERT_EQ(a.series[0].appPresent.valuesMs[static_cast<std::size_t>(i)], (10 + i % 7) + 0.25);
        ASSERT_EQ(a.series[0].appPresent.timeQpc[static_cast<std::size_t>(i)], 1000 + i);
    }
    EXPECT_EQ(a.report.rowsRead, 3000u);
}

// ---- truncated, empty, header-only ---------------------------------------------------------------------------------------

TEST(ExternalFrameLog, TruncatedLastRowIsDiscardedAndCounted) {
    std::string text = pmCsv({{.presentId = "1"}, {.presentId = "2"}, {.presentId = "3"}});
    text.resize(text.size() - 30);   // cut inside the last row, no line end
    const auto log = parseOk(text);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.size(), 2u);
    EXPECT_EQ(log.report.rowsRead, 2u);
    EXPECT_EQ(log.report.truncatedTailRows, 1u);
}

TEST(ExternalFrameLog, UnterminatedCompleteLastRowIsAlsoDiscarded) {
    std::string text = pmCsv({{.presentId = "1"}, {.presentId = "2"}});
    text.resize(text.size() - 2);   // remove only the CRLF: the last cell could still be cut
    const auto log = parseOk(text);
    EXPECT_EQ(log.series[0].appPresent.size(), 1u);
    EXPECT_EQ(log.report.truncatedTailRows, 1u);
}

TEST(ExternalFrameLog, OpenQuoteAtEndOfInputIsATruncatedRow) {
    std::string text = pmCsv({{.presentId = "1"}});
    text += "\"unterminated,1,2";
    const auto log = parseOk(text);
    EXPECT_EQ(log.series[0].appPresent.size(), 1u);
    EXPECT_EQ(log.report.truncatedTailRows, 1u);
}

TEST(ExternalFrameLog, EmptyAndBlankInputIsAnError) {
    for (const std::string& text : {std::string(), std::string("\r\n\r\n"), std::string("\xEF\xBB\xBF")}) {
        const auto r = parseExternalFrameLog(std::string_view(text));
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.error().code, ErrorCode::ParseError);
    }
    std::istringstream empty;
    EXPECT_FALSE(parseExternalFrameLog(empty).ok());
}

TEST(ExternalFrameLog, HeaderOnlyFileIsValidWithNoFrames) {
    for (const std::string& text : {makeCsv(defaultHeader(), {}), join(defaultHeader())}) {   // with and without line end
        const auto log = parseOk(text);
        EXPECT_EQ(log.format, ExternalLogFormat::PresentMonV2Default);
        EXPECT_TRUE(log.series.empty());
        EXPECT_EQ(log.report.rowsRead, 0u);
        EXPECT_EQ(log.report.columnCount, defaultHeader().size());
        EXPECT_TRUE(log.columns.appPresent);
    }
    const auto fvLog = parseOk(makeCsv(frameViewHeader(), {}));
    EXPECT_EQ(fvLog.format, ExternalLogFormat::FrameView);
    EXPECT_TRUE(fvLog.series.empty());
}

// ---- schema errors ----------------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, UnknownHeaderIsUnsupportedFormat) {
    for (const char* text : {"foo,bar,baz\r\n1,2,3\r\n", "Application,Resolution,Runtime,AvgFPS\r\na,b,c,1\r\n"}) {
        const auto r = parseExternalFrameLog(std::string_view(text));
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.error().code, ErrorCode::UnsupportedFormat);
    }
}

TEST(ExternalFrameLog, MissingRequiredColumnsAreSchemaMismatch) {
    const auto r = parseExternalFrameLog(std::string_view("Application,ProcessID,MsBetweenPresents\r\na.exe,1,5\r\n"));
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::SchemaMismatch);
    EXPECT_NE(r.error().userMessage.find("SwapChainAddress"), std::string::npos);
    const auto noDurations = parseExternalFrameLog(std::string_view("ProcessID,SwapChainAddress,PresentRuntime\r\n1,2,DXGI\r\n"));
    ASSERT_FALSE(noDurations.ok());
    EXPECT_EQ(noDurations.error().code, ErrorCode::SchemaMismatch);
}

TEST(ExternalFrameLog, RowsWithWrongCellCountOrBadKeysAreParseErrors) {
    std::string text = pmCsv({{.presentId = "1"}});
    text += "game.exe,100,0x1\r\n";                                       // too few cells
    text += join(std::vector<std::string>(defaultHeader().size() + 3, "1")) + "\r\n";   // extra columns
    Row bad = pm({.pid = "notanumber", .presentId = "9"});
    text += makeCsv(defaultHeader(), {bad}).substr(join(defaultHeader()).size() + 2);
    text += pmCsv({{.presentId = "2"}}).substr(join(defaultHeader()).size() + 2);
    const auto log = parseOk(text);
    EXPECT_EQ(log.report.parseErrors, 3u);
    EXPECT_EQ(log.report.rowsRead, 5u);
    EXPECT_EQ(log.series[0].appPresent.size(), 2u);
}

// ---- limits -------------------------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, ByteCapIsEnforced) {
    const std::string text = pmCsv({{.presentId = "1"}, {.presentId = "2"}});
    ParseLimits limits;
    limits.maxBytes = text.size() - 1;
    const auto r = parseExternalFrameLog(std::string_view(text), limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
    limits.maxBytes = text.size();
    EXPECT_TRUE(parseExternalFrameLog(std::string_view(text), limits).ok());
    std::istringstream in(text);
    limits.maxBytes = 100;
    EXPECT_EQ(parseExternalFrameLog(in, limits).error().code, ErrorCode::LimitExceeded);
}

TEST(ExternalFrameLog, HardByteCapOf64MiBCannotBeRaised) {
    const std::string big(kHardMaxBytes + 1, 'x');
    ParseLimits limits;
    limits.maxBytes = ~0ull;
    const auto r = parseExternalFrameLog(std::string_view(big), limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

TEST(ExternalFrameLog, RowCapIsEnforced) {
    const std::string text = pmCsv({{.presentId = "1"}, {.presentId = "2"}, {.presentId = "3"}});
    ParseLimits limits;
    limits.maxRows = 2;
    const auto r = parseExternalFrameLog(std::string_view(text), limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
    limits.maxRows = 3;
    EXPECT_TRUE(parseExternalFrameLog(std::string_view(text), limits).ok());
}

TEST(ExternalFrameLog, ColumnCapIsEnforced) {
    std::string wide = "ProcessID,SwapChainAddress,MsBetweenPresents";
    for (int i = 0; i < 600; ++i) wide += ",extra" + std::to_string(i);
    wide += "\r\n";
    const auto r = parseExternalFrameLog(std::string_view(wide));
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
    ParseLimits limits;
    limits.maxColumns = 10;
    EXPECT_EQ(parseExternalFrameLog(std::string_view(pmCsv({{.presentId = "1"}})), limits).error().code, ErrorCode::LimitExceeded);
    ParseLimits roomy;
    roomy.maxColumns = 700;
    const auto ok = parseExternalFrameLog(std::string_view(wide), roomy);
    ASSERT_TRUE(ok.ok());
    EXPECT_EQ(ok.value().report.unknownColumnCount, 600u);
    EXPECT_EQ(ok.value().report.unknownColumns.size(), 32u);   // names are count-limited
}

TEST(ExternalFrameLog, StreamCapIsEnforced) {
    const std::string text = pmCsv({{.chain = "0x1"}, {.chain = "0x2", .presentId = "2"}, {.chain = "0x3", .presentId = "3"}});
    ParseLimits limits;
    limits.maxStreams = 2;
    const auto r = parseExternalFrameLog(std::string_view(text), limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

TEST(ExternalFrameLog, OversizedRecordIsSkippedAndCounted) {
    std::string text = pmCsv({{.presentId = "1"}});
    text += makeCsv(defaultHeader(), {pm({.presentId = "2", .app = std::string(5000, 'a')})}).substr(join(defaultHeader()).size() + 2);
    text += pmCsv({{.presentId = "3"}}).substr(join(defaultHeader()).size() + 2);
    ParseLimits limits;
    limits.maxRecordBytes = 1024;
    const auto log = parseOk(text, limits);
    EXPECT_EQ(log.report.oversizedRecords, 1u);
    EXPECT_EQ(log.series[0].appPresent.size(), 2u);
}

TEST(ExternalFrameLog, OversizedHeaderIsAnError) {
    ParseLimits limits;
    limits.maxRecordBytes = 64;
    const auto r = parseExternalFrameLog(std::string_view(pmCsv({{.presentId = "1"}})), limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
}

// ---- hostile content -------------------------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, VeryLongCellDoesNotAllocateUnboundedlyOrCrash) {
    std::string text = pmCsv({{.presentId = "1"}});
    text += std::string(3u * 1024 * 1024, 'z');   // a 3 MiB cell with no line end, then more rows
    text += "\r\n";
    text += pmCsv({{.presentId = "2"}}).substr(join(defaultHeader()).size() + 2);
    const auto log = parseOk(text);
    EXPECT_EQ(log.report.oversizedRecords, 1u);
    EXPECT_EQ(log.series[0].appPresent.size(), 2u);
}

TEST(ExternalFrameLog, UnterminatedQuoteIsBounded) {
    std::string text = pmCsv({{.presentId = "1"}});
    text += "\"" + std::string(200000, 'q') + "\r\n" + pmCsv({{.presentId = "2"}}).substr(join(defaultHeader()).size() + 2);
    const auto r = parseExternalFrameLog(std::string_view(text));
    ASSERT_TRUE(r.ok());
    EXPECT_GE(r.value().report.oversizedRecords, 1u);
}

TEST(ExternalFrameLog, EmbeddedNulBytesAreHandled) {
    std::string app = "ga";
    app.push_back('\0');
    app += "me.exe";
    std::string dur = "16.";
    dur.push_back('\0');
    dur += "5";
    const std::string text = pmCsv({{.presentId = "1", .present = dur, .app = app}, {.presentId = "2", .present = "17.5"}});
    const auto log = parseOk(text);
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].appPresent.valuesMs, (std::vector<double>{17.5}));
    EXPECT_GE(log.report.unreadableCells, 1u);
    EXPECT_EQ(log.series[0].application.find('\0'), std::string::npos);
    // A NUL inside a header name and binary garbage after the header do not crash either.
    std::string odd = "Process";
    odd.push_back('\0');
    odd += "ID,SwapChainAddress,MsBetweenPresents\r\n1,2,3\r\n";
    EXPECT_FALSE(parseExternalFrameLog(std::string_view(odd)).ok());
    std::string garbage = join({"ProcessID", "SwapChainAddress", "MsBetweenPresents"}) + "\r\n";
    for (int i = 0; i < 4096; ++i) garbage.push_back(static_cast<char>(i * 37));
    EXPECT_NO_THROW({ const auto g = parseExternalFrameLog(std::string_view(garbage)); (void)g; });
}

TEST(ExternalFrameLog, ManyExtraColumnsAreListedByNameOnlyAndCountLimited) {
    Header header = {"ProcessID", "SwapChainAddress", "MsBetweenPresents"};
    for (int i = 0; i < 100; ++i) header.push_back("Odd" + std::to_string(i));
    std::vector<Row> rows;
    Row r = {{"ProcessID", "1"}, {"SwapChainAddress", "1"}, {"MsBetweenPresents", "5"}};
    rows.push_back(r);
    const auto log = parseOk(makeCsv(header, rows));
    EXPECT_EQ(log.report.unknownColumnCount, 100u);
    EXPECT_EQ(log.report.unknownColumns.size(), 32u);
    ParseLimits few;
    few.maxUnknownColumnsListed = 3;
    EXPECT_EQ(parseOk(makeCsv(header, rows), few).report.unknownColumns.size(), 3u);
}

// ---- privacy ------------------------------------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, ReportsAndErrorsNeverContainPathsOrUserNames) {
    const std::string path = "C:\\Users\\alice\\Games\\secret\\game.exe";
    Header header = defaultHeader();
    header.push_back("C:\\Users\\alice\\secret.txt");
    header.push_back("/home/alice/secret");
    Row row = pm({.app = path});
    row["C:\\Users\\alice\\secret.txt"] = "x";
    row["/home/alice/secret"] = "y";
    const auto log = parseOk(makeCsv(header, {row}));
    ASSERT_EQ(log.series.size(), 1u);
    EXPECT_EQ(log.series[0].application, "game.exe");   // only a short label, never the directory
    const nlohmann::json report = log.report;
    expectNoPrivateText(report.dump());
    expectNoPrivateText(nlohmann::json(log.metadata).dump());
    expectNoPrivateText(describeFormat());
    for (const auto& name : log.report.unknownColumns) EXPECT_EQ(name, "[path-like name]");
    EXPECT_EQ(log.report.unknownColumnCount, 2u);

    // Failing parses: the message is fixed text plus counts.
    const std::string hostileHeader = "C:\\Users\\alice\\a.csv,/home/alice/secret,Users alice\r\n1,2,3\r\n";
    const auto bad = parseExternalFrameLog(std::string_view(hostileHeader));
    ASSERT_FALSE(bad.ok());
    expectNoPrivateText(nlohmann::json(bad.error()).dump());
    const auto utf16 = parseExternalFrameLog(std::string_view(utf16le("C:\\Users\\alice\\x,y\r\n", true)));
    ASSERT_FALSE(utf16.ok());
    expectNoPrivateText(nlohmann::json(utf16.error()).dump());
    const auto missing = parseExternalFrameLog(std::string_view("Application,ProcessID,MsBetweenPresents,C:\\Users\\alice\\q\r\n"));
    ASSERT_FALSE(missing.ok());
    expectNoPrivateText(nlohmann::json(missing.error()).dump());
}

TEST(ExternalFrameLog, ApplicationLabelIsShortAsciiWithoutDirectory) {
    const std::string longName = "C:/Games/" + std::string(300, 'n') + ".exe";
    const auto log = parseOk(pmCsv({{.presentId = "1", .app = longName}, {.pid = "2", .presentId = "1", .app = "caf\xC3\xA9.exe"}}));
    ASSERT_EQ(log.series.size(), 2u);
    for (const auto& s : log.series) {
        EXPECT_LE(s.application.size(), 64u);
        for (const char c : s.application) EXPECT_TRUE(c >= 0x20 && c < 0x7F);
        EXPECT_EQ(s.application.find('/'), std::string::npos);
    }
}

// ---- descriptions and JSON ----------------------------------------------------------------------------------------------------------------------------

TEST(ExternalFrameLog, FormatNamesDescriptionsAndJson) {
    for (const auto f : {ExternalLogFormat::PresentMonV2Default, ExternalLogFormat::PresentMonV1,
                         ExternalLogFormat::PresentMonV2Metrics, ExternalLogFormat::FrameView}) {
        const auto name = formatName(f);
        EXPECT_EQ(parseFormatName(name), f);
        EXPECT_FALSE(describeFormat(f).empty());
        EXPECT_NE(describeFormat().find(std::string(name)), std::string::npos);
        EXPECT_EQ(nlohmann::json(f).get<std::string>(), std::string(name));
    }
    EXPECT_FALSE(parseFormatName("nonsense").has_value());
    const auto log = parseOk(fvCsv({{.pcl = "1.5"}}));
    const nlohmann::json j = log.report;
    EXPECT_EQ(j.at("format"), "frameview");
    EXPECT_EQ(j.at("rows_read"), 1);
    EXPECT_TRUE(j.at("na_cells").is_object());
    const nlohmann::json m = log.metadata;
    EXPECT_EQ(m.at("gpu"), "Synthetic GPU 1");
}
