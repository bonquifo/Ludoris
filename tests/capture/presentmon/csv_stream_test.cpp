#include "../../../src/capture/presentmon/csv_stream.h"

#include <gtest/gtest.h>

namespace ludoris::capture::presentmon {
namespace {

using Records = std::vector<CsvStreamParser::Record>;

Records parseWhole(const std::string& text, bool finish = true) {
    Records out;
    CsvStreamParser p;
    p.feed(text, [&](const CsvStreamParser::Record& r) { out.push_back(r); });
    if (finish) p.finish();
    return out;
}

Records parseInPieces(const std::string& text, std::size_t piece, bool finish = true) {
    Records out;
    CsvStreamParser p;
    for (std::size_t i = 0; i < text.size(); i += piece)
        p.feed(std::string_view(text).substr(i, piece), [&](const CsvStreamParser::Record& r) { out.push_back(r); });
    if (finish) p.finish();
    return out;
}

TEST(CsvStreamTest, ParsesCrlfRowsAndEmptyAndNaFields) {
    const auto r = parseWhole("a,b,c\r\n1,,NA\r\n\r\n2,3,4\r\n");
    ASSERT_EQ(r.size(), 3u);   // the blank line is skipped
    EXPECT_EQ(r[1], (CsvStreamParser::Record{"1", "", "NA"}));
    EXPECT_EQ(r[2], (CsvStreamParser::Record{"2", "3", "4"}));
}

TEST(CsvStreamTest, AcceptsBareLineFeeds) {
    const auto r = parseWhole("a,b\n1,2\n");
    ASSERT_EQ(r.size(), 2u);
    EXPECT_EQ(r[1], (CsvStreamParser::Record{"1", "2"}));
}

TEST(CsvStreamTest, QuotedFieldsWithCommasQuotesAndLineBreaks) {
    const auto r = parseWhole("name,v\r\n\"My, Game\",1\r\n\"say \"\"hi\"\"\",2\r\n\"two\r\nlines\",3\r\n");
    ASSERT_EQ(r.size(), 4u);
    EXPECT_EQ(r[1][0], "My, Game");
    EXPECT_EQ(r[2][0], "say \"hi\"");
    EXPECT_EQ(r[3][0], "two\r\nlines");
    EXPECT_EQ(r[3][1], "3");
}

TEST(CsvStreamTest, EveryChunkingGivesTheSameRecords) {
    std::string text = "Application,ProcessID,PresentId\r\n";
    for (int i = 0; i < 50; ++i)
        text += "\"game, v" + std::to_string(i) + "\"," + std::to_string(1000 + i) + ",\"" + std::to_string(i) + "\"\"x\"\r\n";
    text += "tail,NA,\r\n";
    const auto whole = parseWhole(text);
    for (std::size_t piece : {1u, 2u, 3u, 7u, 64u, 1000u}) {
        EXPECT_EQ(parseInPieces(text, piece), whole) << "piece size " << piece;
    }
    EXPECT_EQ(whole.size(), 52u);
}

TEST(CsvStreamTest, CrlfSplitAcrossReads) {
    CsvStreamParser p;
    Records out;
    const auto cb = [&](const CsvStreamParser::Record& r) { out.push_back(r); };
    p.feed("a,b\r", cb);
    EXPECT_TRUE(out.empty());
    p.feed("\n1,2\r", cb);
    ASSERT_EQ(out.size(), 1u);
    p.feed("\n", cb);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[1], (CsvStreamParser::Record{"1", "2"}));
}

TEST(CsvStreamTest, UnterminatedTrailingRowIsDiscardedAndCounted) {
    CsvStreamParser p;
    Records out;
    p.feed("a,b\r\n1,2\r\n3,45", [&](const CsvStreamParser::Record& r) { out.push_back(r); });
    p.finish();
    ASSERT_EQ(out.size(), 2u);   // "3,45" may be cut off mid-field and must not be trusted
    EXPECT_EQ(p.discardedTailRecords(), 1u);
}

TEST(CsvStreamTest, OversizedRecordIsDroppedAndParsingResumes) {
    CsvStreamParser p(16);
    Records out;
    p.feed("a,b\r\n" + std::string(100, 'x') + ",1\r\nok,2\r\n", [&](const CsvStreamParser::Record& r) { out.push_back(r); });
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[1][0], "ok");
    EXPECT_EQ(p.oversizedRecords(), 1u);
}

TEST(CsvStreamTest, Utf16StreamIsDetectedAndNotParsed) {
    CsvStreamParser p;
    Records out;
    const std::string utf16("\xFF\xFE" "A\0,\0B\0\r\0\n\0", 12);
    p.feed(utf16, [&](const CsvStreamParser::Record& r) { out.push_back(r); });
    EXPECT_TRUE(p.utf16Detected());
    EXPECT_TRUE(out.empty());
}

TEST(CsvCellTest, NumbersMissingAndInvalid) {
    EXPECT_EQ(parseNumberCell("8.3333").kind, CellKind::Number);
    EXPECT_DOUBLE_EQ(parseNumberCell("8.3333").value, 8.3333);
    EXPECT_DOUBLE_EQ(parseNumberCell("-1.5").value, -1.5);
    EXPECT_DOUBLE_EQ(parseNumberCell(" 2 ").value, 2.0);
    EXPECT_EQ(parseNumberCell("NA").kind, CellKind::Missing);
    EXPECT_EQ(parseNumberCell("na").kind, CellKind::Missing);
    EXPECT_EQ(parseNumberCell("").kind, CellKind::Missing);
    EXPECT_EQ(parseNumberCell("   ").kind, CellKind::Missing);
    EXPECT_EQ(parseNumberCell("abc").kind, CellKind::Invalid);
    EXPECT_EQ(parseNumberCell("1.2.3").kind, CellKind::Invalid);
    EXPECT_EQ(parseNumberCell("nan").kind, CellKind::Invalid);
    EXPECT_EQ(parseNumberCell("inf").kind, CellKind::Invalid);
}

TEST(CsvCellTest, Integers) {
    EXPECT_EQ(parseInt64("1000000").value(), 1'000'000);
    EXPECT_EQ(parseInt64("-5").value(), -5);
    EXPECT_FALSE(parseInt64("1.5").has_value());
    EXPECT_FALSE(parseInt64("").has_value());
    EXPECT_EQ(parseUint64("0x000001F2A3B4C5D0").value(), 0x1F2A3B4C5D0ull);
    EXPECT_EQ(parseUint64("18446744073709551615").value(), 18446744073709551615ull);
    EXPECT_FALSE(parseUint64("-1").has_value());
}

}  // namespace
}  // namespace ludoris::capture::presentmon
