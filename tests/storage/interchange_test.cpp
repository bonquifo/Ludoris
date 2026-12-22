#include "../../src/domain/dto/capture.h"
#include "../../src/storage/interchange.h"
#include "../../src/storage/redaction.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <cmath>
#include <sstream>

namespace ludoris::storage {
namespace {

using testing::TempDir;

// ---------- CSV ----------

TEST(CsvTest, QuotesPerRfc4180) {
    EXPECT_EQ(csvEscapeText("plain"), "plain");
    EXPECT_EQ(csvEscapeText("a,b"), "\"a,b\"");
    EXPECT_EQ(csvEscapeText("say \"hi\""), "\"say \"\"hi\"\"\"");
    EXPECT_EQ(csvEscapeText("line1\nline2"), "\"line1\nline2\"");
    EXPECT_EQ(csvEscapeText("cr\rlf"), "\"cr\rlf\"");
}

TEST(CsvTest, FormulaInjectionGuard) {
    // Every leading trigger character is neutralized with an apostrophe.
    const char* triggers[] = {"=1+1", "+1+1", "-1+1", "@SUM(A1)", "\tcmd", "\rcmd"};
    for (const char* t : triggers) {
        const std::string out = csvEscapeText(t);
        const std::string unquoted = out.front() == '"' ? out.substr(1) : out;
        EXPECT_EQ(unquoted.front(), '\'') << "cell not guarded: " << out;
    }
    EXPECT_EQ(csvEscapeText("=cmd|' /C calc'!A0"), "\"'=cmd|' /C calc'!A0\"");
    EXPECT_EQ(csvEscapeText("=HYPERLINK(\"http://x\",\"y\")"), "\"'=HYPERLINK(\"\"http://x\"\",\"\"y\"\")\"");
    // Mid-text triggers are fine.
    EXPECT_EQ(csvEscapeText("a=b"), "a=b");
    EXPECT_EQ(csvEscapeText("x-1"), "x-1");
}

TEST(CsvTest, NumbersAreNeverGuardedAndMissingValuesAreEmpty) {
    EXPECT_EQ(csvFormatCell(CsvCell{std::int64_t{-42}}), "-42");
    EXPECT_EQ(csvFormatCell(CsvCell{-0.5}), "-0.5");
    EXPECT_EQ(csvFormatCell(CsvCell{std::numeric_limits<double>::quiet_NaN()}), "");
    EXPECT_EQ(csvFormatCell(CsvCell{std::numeric_limits<double>::infinity()}), "");
    EXPECT_EQ(csvFormatCell(CsvCell{std::monostate{}}), "");
    EXPECT_EQ(csvFormatCell(CsvCell{std::int64_t{9'000'000'000'000'000'001LL}}), "9000000000000000001");
    EXPECT_EQ(csvFormatCell(CsvCell{16.666666666666668}), "16.666666666666668") << "shortest round-trip form";
}

TEST(CsvTest, WriterEmitsCrlfRows) {
    std::ostringstream out;
    CsvWriter w(out);
    w.writeRow({CsvCell{std::string("name")}, CsvCell{std::string("fps")}});
    w.writeRow({CsvCell{std::string("=evil()")}, CsvCell{144.5}});
    w.writeRow({CsvCell{std::monostate{}}, CsvCell{std::int64_t{-1}}});
    EXPECT_EQ(out.str(), "name,fps\r\n\"'=evil()\",144.5\r\n,-1\r\n");
}

// ---------- HTML ----------

TEST(HtmlTest, EscapesTextAndAttributes) {
    EXPECT_EQ(escapeHtmlText("<script>alert('x')</script> & \"q\""), "&lt;script&gt;alert(&#39;x&#39;)&lt;/script&gt; &amp; &quot;q&quot;");
    EXPECT_EQ(escapeHtmlText("日本語 🎮"), "日本語 🎮");
    EXPECT_EQ(escapeHtmlText(std::string("a\x01" "b\x7f" "c")), "abc") << "control characters are dropped";
    EXPECT_EQ(escapeHtmlText("tab\tnl\n"), "tab\tnl\n");
    EXPECT_EQ(escapeHtmlAttribute("\" onmouseover=\"alert(1)"), "&quot; onmouseover&#61;&quot;alert(1)");
    EXPECT_EQ(escapeHtmlAttribute("`x`"), "&#96;x&#96;");
}

// ---------- redaction ----------

RedactionContext testContext(bool includePaths = false) {
    RedactionContext c;
    c.userNames = {"alice"};
    c.computerNames = {"ALICE-PC"};
    c.includePaths = includePaths;
    return c;
}

nlohmann::json sampleExport() {
    return nlohmann::json::parse(R"({
      "schema": "ludoris.export/1.0",
      "sessionId": "5b7d0b52-6a2f-4d2c-9f3a-0a8a8d2f7e11",
      "game": {"displayName": "Space Game", "selectedPath": "C:\\Users\\alice\\Games\\Space Game\\space.exe", "folder": "C:\\Users\\alice\\Games"},
      "hardware": {
        "gpus": [{"name": "NVIDIA GeForce RTX 5090", "uuid": "GPU-1234abcd-0000-1111-2222-333344445555", "pciDeviceId": 10372}],
        "storage": [{"model": "Samsung SSD 990 PRO 2TB", "serialNumber": "S6Z1NJ0W123456X"}],
        "memory": [{"partNumber": "KF560C32-32", "serial": "ABCDEF12"}]
      },
      "machine": {"computerName": "ALICE-PC", "userName": "alice"},
      "notes": "Crash dump at C:\\Users\\alice\\AppData\\Local\\CrashDumps\\space.exe.1234.dmp was written by ALICE-PC for alice.",
      "metrics": {"avgFps": 143.7, "samples": [1, 2, 3]}
    })");
}

TEST(RedactionTest, StripsPathsSerialsUuidsAndNamesButKeepsModelsAndIds) {
    RedactionReport report;
    const auto out = redactJson(sampleExport(), testContext(), &report);
    const std::string text = out.dump();
    EXPECT_EQ(text.find("C:\\\\Users"), std::string::npos) << text;
    EXPECT_EQ(text.find("alice"), std::string::npos) << text;
    EXPECT_EQ(text.find("ALICE-PC"), std::string::npos) << text;
    EXPECT_EQ(text.find("S6Z1NJ0W123456X"), std::string::npos);
    EXPECT_EQ(text.find("ABCDEF12"), std::string::npos);
    EXPECT_EQ(text.find("GPU-1234abcd"), std::string::npos);

    // Kept.
    EXPECT_EQ(out["sessionId"], "5b7d0b52-6a2f-4d2c-9f3a-0a8a8d2f7e11");
    EXPECT_EQ(out["hardware"]["gpus"][0]["name"], "NVIDIA GeForce RTX 5090");
    EXPECT_EQ(out["hardware"]["gpus"][0]["pciDeviceId"], 10372);
    EXPECT_EQ(out["hardware"]["storage"][0]["model"], "Samsung SSD 990 PRO 2TB");
    EXPECT_EQ(out["hardware"]["memory"][0]["partNumber"], "KF560C32-32");
    EXPECT_EQ(out["metrics"]["avgFps"], 143.7);
    EXPECT_EQ(out["game"]["displayName"], "Space Game");
    EXPECT_EQ(out["game"]["selectedPath"], "[path:executable]/space.exe");
    EXPECT_EQ(out["game"]["folder"], "[path:folder]/Games");
    EXPECT_EQ(out["hardware"]["storage"][0]["serialNumber"], "[redacted]");
    EXPECT_EQ(out["machine"]["computerName"], "[redacted]");
    EXPECT_NE(std::string(out["notes"]).find("[path:file]/space.exe.1234.dmp"), std::string::npos) << out["notes"];
    EXPECT_NE(std::string(out["notes"]).find("[computer]"), std::string::npos);
    EXPECT_NE(std::string(out["notes"]).find("[user]"), std::string::npos);

    EXPECT_GE(report.pathsRedacted, 3);
    EXPECT_GE(report.identifiersRedacted, 4);
    EXPECT_GE(report.namesRedacted, 2);
}

TEST(RedactionTest, OptInKeepsPathsButStillRemovesSerialsAndMachineNames) {
    const auto out = redactJson(sampleExport(), testContext(true));
    EXPECT_EQ(out["game"]["selectedPath"], "C:\\Users\\alice\\Games\\Space Game\\space.exe");
    EXPECT_EQ(out["hardware"]["storage"][0]["serialNumber"], "[redacted]");
    EXPECT_EQ(out["hardware"]["gpus"][0]["uuid"], "[redacted]");
    EXPECT_EQ(out["machine"]["computerName"], "[redacted]");
    EXPECT_NE(std::string(out["notes"]).find("C:\\Users\\alice\\AppData"), std::string::npos) << "opted-in paths are kept verbatim";
    EXPECT_NE(std::string(out["notes"]).find("[computer]"), std::string::npos);
}

TEST(RedactionTest, NullIdentifiersStayNull) {
    nlohmann::json in = {{"serialNumber", nullptr}, {"serialStatus", "unsupported"}};
    const auto out = redactJson(in, testContext());
    EXPECT_TRUE(out["serialNumber"].is_null()) << "a missing value must not become the string [redacted]";
    EXPECT_EQ(out["serialStatus"], "unsupported");
}

TEST(RedactionTest, TextPathDetection) {
    const auto ctx = testContext();
    EXPECT_EQ(redactText("opened D:\\Games\\X\\x.exe, then quit.", ctx), "opened [path:executable]/x.exe, then quit.");
    EXPECT_EQ(redactText("share \\\\nas\\games\\x.exe ok", ctx), "share [path:executable]/x.exe ok");
    EXPECT_EQ(redactText("no paths here: 12:30 and a:b", ctx), "no paths here: 12:30 and a:b");
    EXPECT_EQ(redactText("Alice and ALICE and alice", ctx), "[user] and [user] and [user]");
    EXPECT_TRUE(looksLikeAbsolutePath("C:/x"));
    EXPECT_FALSE(looksLikeAbsolutePath("relative\\x"));
    EXPECT_EQ(pathCategoryAndName("C:\\Games\\Foo\\"), "[path:folder]/Foo");
}

// ---------- import guards ----------

TEST(ImportGuardTest, RejectsOversizeFilesBeforeReading) {
    TempDir dir("import");
    const auto f = dir.path() / L"big.json";
    testing::writeText(f, std::string(2000, ' ') + "{}");
    ImportLimits limits;
    limits.maxBytes = 1000;
    auto r = readBoundedFile(f, limits);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::LimitExceeded);
    limits.maxBytes = 5000;
    EXPECT_TRUE(readBoundedFile(f, limits).ok());
    EXPECT_EQ(readBoundedFile(dir.path() / L"nope.json", limits).error().code, ErrorCode::NotFound);
}

TEST(ImportGuardTest, ParsesWithinLimitsAndRejectsHostileShapes) {
    ImportLimits limits;
    limits.maxDepth = 8;
    limits.maxStringBytes = 100;
    limits.maxObjectKeys = 5;
    EXPECT_TRUE(parseBoundedJson(R"({"a":[1,2,{"b":"c"}]})", limits).ok());

    std::string deep(50, '[');
    deep += std::string(50, ']');
    EXPECT_EQ(parseBoundedJson(deep, limits).error().code, ErrorCode::ParseError);
    std::string veryDeep(200000, '[');
    EXPECT_EQ(parseBoundedJson(veryDeep, ImportLimits{}).error().code, ErrorCode::ParseError) << "must not overflow the stack";

    EXPECT_EQ(parseBoundedJson("{\"s\":\"" + std::string(500, 'x') + "\"}", limits).error().code, ErrorCode::ParseError);
    EXPECT_EQ(parseBoundedJson(R"({"1":1,"2":2,"3":3,"4":4,"5":5,"6":6})", limits).error().code, ErrorCode::ParseError);
    EXPECT_EQ(parseBoundedJson("{not json", limits).error().code, ErrorCode::ParseError);
    EXPECT_EQ(parseBoundedJson("", limits).error().code, ErrorCode::ParseError);
}

TEST(ImportGuardTest, SchemaAllowlist) {
    ImportLimits limits;
    limits.allowedSchemas = {"ludoris.export/1.0"};
    EXPECT_TRUE(requireAllowedSchema(nlohmann::json{{"schema", "ludoris.export/1.0"}}, limits).ok());
    EXPECT_EQ(requireAllowedSchema(nlohmann::json{{"schema", "ludoris.export/2.0"}}, limits).error().code, ErrorCode::UnsupportedFormat);
    EXPECT_EQ(requireAllowedSchema(nlohmann::json{{"nope", 1}}, limits).error().code, ErrorCode::SchemaMismatch);
    EXPECT_EQ(requireAllowedSchema(nlohmann::json::array(), limits).error().code, ErrorCode::SchemaMismatch);
}

TEST(FieldReaderTest, StrictExtraction) {
    const auto doc = nlohmann::json::parse(R"({
      "id": "5b7d0b52-6a2f-4d2c-9f3a-0a8a8d2f7e11", "name": "Game", "count": 5, "big": 9223372036854775807,
      "ratio": 0.5, "flag": true, "state": "completed", "nothing": null, "list": [1,2,3], "obj": {"x": 1},
      "ctl": "bad\u0001text", "neg": -5, "huge": 18446744073709551615
    })");
    FieldReader r(doc, "$");
    EXPECT_EQ(r.uuid("id").value(), "5b7d0b52-6a2f-4d2c-9f3a-0a8a8d2f7e11");
    EXPECT_EQ(r.str("name", 10).value(), "Game");
    EXPECT_FALSE(r.str("name", 2).ok());
    EXPECT_FALSE(r.str("count", 10).ok());
    EXPECT_FALSE(r.str("ctl", 50).ok());
    EXPECT_EQ(r.integer("count", 0, 10).value(), 5);
    EXPECT_FALSE(r.integer("count", 6, 10).ok());
    EXPECT_FALSE(r.integer("ratio", 0, 10).ok());
    EXPECT_EQ(r.integer("big", 0, INT64_MAX).value(), INT64_MAX);
    EXPECT_FALSE(r.integer("huge", 0, INT64_MAX).ok());
    EXPECT_EQ(r.integer("neg", -10, 10).value(), -5);
    EXPECT_DOUBLE_EQ(r.number("ratio", 0, 1).value(), 0.5);
    EXPECT_FALSE(r.number("ratio", 0.6, 1).ok());
    EXPECT_TRUE(r.boolean("flag").value());
    EXPECT_FALSE(r.boolean("count").ok());
    EXPECT_EQ(r.enumValue<CaptureState>("state").value(), CaptureState::Completed);
    EXPECT_FALSE(r.enumValue<CaptureState>("name").ok());
    EXPECT_FALSE(r.optStr("nothing", 5).value().has_value());
    EXPECT_FALSE(r.optStr("absent", 5).value().has_value());
    EXPECT_EQ(r.optStr("name", 10).value().value(), "Game");
    EXPECT_FALSE(r.optNumber("ratio", 0, 0.1).ok());
    EXPECT_TRUE(r.array("list", 3).ok());
    EXPECT_FALSE(r.array("list", 2).ok());
    EXPECT_FALSE(r.array("obj", 5).ok());
    EXPECT_TRUE(r.object("obj").ok());
    EXPECT_FALSE(r.uuid("name").ok());
    const auto err = r.integer("count", 6, 10).error();
    EXPECT_NE(err.userMessage.find("$.count"), std::string::npos) << "errors name the offending field";
}

}  // namespace
}  // namespace ludoris::storage
