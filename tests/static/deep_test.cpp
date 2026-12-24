#include "../../src/inspection/deep_export.h"
#include "../../src/inspection/ghidra_adapter.h"
#include "../../src/platform/text.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <fstream>

namespace ludoris::inspection {
namespace {

using testing::TempDir;
namespace fs = std::filesystem;

void writeFileText(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << text;
}

fs::path fakeGhidra(const fs::path& root, const std::string& version, const std::string& javaMin = "") {
    writeFileText(root / "support" / "analyzeHeadless.bat", "@echo off\r\n");
    std::string props = "application.name=Ghidra\napplication.version=" + version + "\n";
    if (!javaMin.empty()) props += "application.java.min=" + javaMin + "\n";
    writeFileText(root / "Ghidra" / "application.properties", props);
    return root;
}

fs::path fakeJdk(const fs::path& root, const std::string& version) {
    writeFileText(root / "bin" / "javac.exe", "");
    writeFileText(root / "release", "JAVA_VERSION=\"" + version + "\"\n");
    return root;
}

nlohmann::json validExport() {
    return nlohmann::json::parse(R"({
      "schema":"ludoris.deep_export/1.0","ghidraVersion":"12.2","imageBase":5368709120,"analyzed":true,"functionCount":1200,
      "sections":[{"name":".text","rva":4096,"size":65536,"executable":true}],
      "apis":[{"category":"allocator","name":"HeapAlloc","functionCount":12,"xrefCount":40,
               "functions":[{"entryRva":4608,"name":"engine_alloc","xrefCount":9},{"entryRva":5000,"name":null,"xrefCount":3}]},
              {"category":"graphics","name":"CreateDXGIFactory1","functionCount":1,"xrefCount":1,"functions":[{"entryRva":8192,"name":null,"xrefCount":1}]}]})");
}

const std::string kSha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

TEST(DeepDiscoveryTest, AcceptsSupportedInstallsAndRejectsOthers) {
    TempDir dir("ghidra");
    auto ok = discoverGhidra(fakeGhidra(dir.path() / "g122", "12.2"));
    ASSERT_TRUE(ok.ok()) << ok.error().userMessage;
    EXPECT_EQ(ok.value().version, "12.2");
    EXPECT_EQ(ok.value().requiredJavaMajor, 25);

    auto older = discoverGhidra(fakeGhidra(dir.path() / "g121", "12.1.4"));
    ASSERT_TRUE(older.ok());
    EXPECT_EQ(older.value().requiredJavaMajor, 21);

    auto explicitMin = discoverGhidra(fakeGhidra(dir.path() / "gx", "12.3", "27"));
    ASSERT_TRUE(explicitMin.ok());
    EXPECT_EQ(explicitMin.value().requiredJavaMajor, 27);

    auto tooOld = discoverGhidra(fakeGhidra(dir.path() / "g11", "11.4"));
    ASSERT_FALSE(tooOld.ok());
    EXPECT_EQ(tooOld.error().code, ErrorCode::Unsupported);

    fs::create_directories(dir.path() / "empty");
    auto none = discoverGhidra(dir.path() / "empty");
    ASSERT_FALSE(none.ok());
    EXPECT_EQ(none.error().code, ErrorCode::Unsupported);

    writeFileText(dir.path() / "noprops" / "support" / "analyzeHeadless.bat", "");
    EXPECT_FALSE(discoverGhidra(dir.path() / "noprops").ok());
}

TEST(DeepDiscoveryTest, JdkMustBeAJdkOfTheRequiredVersion) {
    TempDir dir("jdk");
    auto g = discoverGhidra(fakeGhidra(dir.path() / "g", "12.2"));
    ASSERT_TRUE(g.ok());

    auto good = resolveJdk(g.value(), fakeJdk(dir.path() / "jdk25", "25.0.5"));
    ASSERT_TRUE(good.ok()) << good.error().technicalDetail;
    EXPECT_EQ(good.value().major, 25);

    auto tooOld = resolveJdk(g.value(), fakeJdk(dir.path() / "jdk21", "21.0.9"));
    // Falls through to JAVA_HOME/PATH; on a machine without a JDK 25 that is an explicit refusal naming the cause.
    if (!tooOld.ok()) {
        EXPECT_EQ(tooOld.error().code, ErrorCode::Unsupported);
        EXPECT_FALSE(tooOld.error().technicalDetail.empty());
    }

    writeFileText(dir.path() / "jre" / "release", "JAVA_VERSION=\"25.0.5\"\n");   // no javac: a JRE is not enough
    auto jre = resolveJdk(g.value(), dir.path() / "jre");
    if (jre.ok()) EXPECT_NE(jre.value().home, dir.path() / "jre");

    auto legacy = discoverGhidra(fakeGhidra(dir.path() / "g8", "12.0", "8"));
    ASSERT_TRUE(legacy.ok());
    auto java8 = resolveJdk(legacy.value(), fakeJdk(dir.path() / "jdk8", "1.8.0_402"));
    ASSERT_TRUE(java8.ok());
    EXPECT_EQ(java8.value().major, 8);
}

TEST(DeepDiscoveryTest, CapabilityReportsWhyItIsUnavailable) {
    TempDir dir("cap");
    auto store = storage::Store::open(dir.path() / "data");
    ASSERT_TRUE(store.ok());
    GhidraOptions o;
    o.ghidraHome = dir.path() / "nowhere";
    GhidraAnalyzer a(store.value()->root(), o);
    std::string reason;
    EXPECT_EQ(a.capabilityStatus({}, reason), MetricStatus::Unsupported);
    EXPECT_FALSE(reason.empty());

    auto r = a.analyze(dir.path() / "x.exe", kSha, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Unsupported);
}

TEST(DeepDiscoveryTest, FoldersJavaCannotNameAreRefusedWithThatReason) {
    TempDir dir("cap-names");
    const fs::path odd = dir.path() / L"tools \u6e2c";
    if (fitsAnsiCodePage(odd.wstring())) GTEST_SKIP() << "this PC's code page has the character";
    const auto ghidra = discoverGhidra(fakeGhidra(odd / "ghidra", "12.2"));
    ASSERT_FALSE(ghidra.ok());
    EXPECT_NE(ghidra.error().userMessage.find("Java cannot run from a folder"), std::string::npos) << ghidra.error().userMessage;
    const auto jdk = describeJdk(fakeJdk(odd / "jdk", "25.0.5"));
    ASSERT_FALSE(jdk.ok());
    EXPECT_NE(jdk.error().userMessage.find("Java cannot run from a folder"), std::string::npos) << jdk.error().userMessage;
}

TEST(DeepExportTest, WatchListIsConsistent) {
    std::set<std::string> seen;
    for (const auto& w : watchedApis()) EXPECT_TRUE(seen.insert(std::string(w.category) + "/" + w.name).second);
    const std::string file = watchFileContents();
    EXPECT_NE(file.find("allocator\tHeapAlloc\n"), std::string::npos);
    EXPECT_EQ(std::count(file.begin(), file.end(), '\n'), static_cast<std::ptrdiff_t>(watchedApis().size()));
}

TEST(DeepExportTest, ValidExportBecomesProvenancedEvidence) {
    auto r = evidenceFromDeepExport(validExport(), kSha);
    ASSERT_TRUE(r.ok()) << r.error().technicalDetail;
    ASSERT_EQ(r.value().evidence.size(), 2u);
    EXPECT_FALSE(r.value().analysisIncomplete);
    const auto& e = r.value().evidence[0];
    EXPECT_EQ(e.source, "ghidra");
    EXPECT_EQ(e.area, EvidenceArea::MemoryApi);
    EXPECT_EQ(e.strength, EvidenceStrength::Weak);
    EXPECT_EQ(e.moduleName, "HeapAlloc");
    EXPECT_EQ(e.rva, 4608u);
    EXPECT_FALSE(e.ruleId.empty());
    EXPECT_FALSE(e.ruleVersion.empty());
    EXPECT_NE(e.observed.find("engine_alloc"), std::string::npos);
    EXPECT_EQ(r.value().evidence[1].area, EvidenceArea::GraphicsApi);
    EXPECT_EQ(r.value().details["functionCount"], 1200);
    EXPECT_EQ(r.value().details["sections"].size(), 1u);
}

TEST(DeepExportTest, NotAnalyzedMeansIncomplete) {
    auto doc = validExport();
    doc["analyzed"] = false;
    auto r = evidenceFromDeepExport(doc, kSha);
    ASSERT_TRUE(r.ok());
    EXPECT_TRUE(r.value().analysisIncomplete);
}

TEST(DeepExportTest, MalformedDocumentsAreRejected) {
    auto expectBad = [](nlohmann::json doc, const char* what) {
        auto r = evidenceFromDeepExport(doc, kSha);
        ASSERT_FALSE(r.ok()) << what;
        EXPECT_EQ(r.error().code, ErrorCode::SchemaMismatch) << what;
    };
    {
        auto d = validExport();
        d["schema"] = "ludoris.deep_export/2.0";
        expectBad(d, "schema");
    }
    {
        auto d = validExport();
        d["apis"][0]["name"] = "NotWatched";
        expectBad(d, "unwatched api");
    }
    {
        auto d = validExport();
        d["apis"][0]["category"] = "graphics";   // HeapAlloc is not a graphics API
        expectBad(d, "category mismatch");
    }
    {
        auto d = validExport();
        d["apis"].push_back(d["apis"][0]);
        expectBad(d, "duplicate");
    }
    {
        auto d = validExport();
        d["apis"][0]["functions"][0]["entryRva"] = -5;
        expectBad(d, "negative rva");
    }
    {
        auto d = validExport();
        d["apis"][0]["functions"][0]["name"] = 7;
        expectBad(d, "name type");
    }
    {
        auto d = validExport();
        d["analyzed"] = "yes";
        expectBad(d, "analyzed type");
    }
    {
        auto d = validExport();
        d["sections"] = "none";
        expectBad(d, "sections type");
    }
    {
        auto d = validExport();
        d["apis"][0]["functions"] = nlohmann::json::array();
        for (int i = 0; i < 101; ++i) d["apis"][0]["functions"].push_back({{"entryRva", i}, {"name", nullptr}, {"xrefCount", 1}});
        expectBad(d, "too many functions");
    }
    expectBad(nlohmann::json::array(), "not an object");
    expectBad(nlohmann::json::object(), "empty object");
}

TEST(DeepExportTest, NoDecompiledTextOrPathsCanSurvive) {
    auto d = validExport();
    d["apis"][0]["functions"][0]["decompiled"] = "int main() {}";   // unknown fields are ignored, never copied
    d["programPath"] = "C:\\Games\\secret.exe";
    auto r = evidenceFromDeepExport(d, kSha);
    ASSERT_TRUE(r.ok());
    const std::string all = nlohmann::json(r.value().evidence).dump() + r.value().details.dump();
    EXPECT_EQ(all.find("int main"), std::string::npos);
    EXPECT_EQ(all.find("secret.exe"), std::string::npos);
}

}  // namespace
}  // namespace ludoris::inspection
