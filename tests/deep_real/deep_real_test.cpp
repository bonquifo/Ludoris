// Real validation of the deep analyzer: needs a Ghidra 12.x install (GHIDRA_INSTALL_DIR or C:\Tools\ghidra_12.2_PUBLIC)
// and a matching JDK. Without them every test is skipped, and the skip text is what the gate document records.
#include "../../src/inspection/ghidra_adapter.h"
#include "../../src/inspection/inspection_service.h"
#include "../../src/platform/sha256.h"
#include "../../src/platform/text.h"
#include "../../src/storage/profile_service.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <fstream>

#include <thread>

namespace ludoris::inspection {
namespace {

namespace fs = std::filesystem;
using testing::TempDir;

struct Toolchain {
    std::optional<fs::path> ghidra;
    std::optional<fs::path> jdk;
};

Toolchain findToolchain() {
    Toolchain t;
    wchar_t buf[1024];
    const DWORD n = GetEnvironmentVariableW(L"GHIDRA_INSTALL_DIR", buf, 1024);
    if (n > 0 && n < 1024) t.ghidra = fs::path(std::wstring(buf, n));
    else if (fs::exists(L"C:\\Tools\\ghidra_12.2_PUBLIC")) t.ghidra = fs::path(L"C:\\Tools\\ghidra_12.2_PUBLIC");
    if (fs::exists(L"C:\\Tools\\jdk-25")) {
        for (const auto& d : fs::directory_iterator(L"C:\\Tools\\jdk-25"))
            if (fs::exists(d.path() / L"bin" / L"javac.exe")) t.jdk = d.path();
    }
    return t;
}

struct Env {
    TempDir dir{"deepreal"};
    std::unique_ptr<storage::Store> store;
    Toolchain tools = findToolchain();
    bool usable = false;

    Env() {
        auto s = storage::Store::open(dir.path() / L"data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        if (tools.ghidra) {
            GhidraOptions o;
            o.ghidraHome = tools.ghidra;
            o.javaHome = tools.jdk;
            GhidraAnalyzer a(store->root(), o);
            std::string reason;
            usable = a.capabilityStatus({}, reason) == MetricStatus::Ok;
        }
    }
    GhidraOptions options() const {
        GhidraOptions o;
        o.ghidraHome = tools.ghidra;
        o.javaHome = tools.jdk;
        o.analysisTimeoutPerFileSeconds = 300;
        return o;
    }
    fs::path copyFixture(const std::wstring& folder, bool withPdb) const {
        const fs::path src = fs::path(LUDORIS_FX_GFX);
        const fs::path dst = dir.path() / folder;
        fs::create_directories(dst);
        fs::copy_file(src, dst / src.filename());
        fs::path pdb = src;
        pdb.replace_extension(L".pdb");
        if (withPdb && fs::exists(pdb)) fs::copy_file(pdb, dst / pdb.filename());
        return dst / src.filename();
    }
    std::string logText() const {
        std::string out;
        std::error_code ec;
        for (const auto& d : fs::directory_iterator(store->root().dir(storage::Dir::Logs), ec)) {
            std::ifstream f(d.path());
            out += std::string(std::istreambuf_iterator<char>(f), {});
        }
        return out;
    }
    std::size_t ghidraTempDirs() const {
        std::size_t n = 0;
        std::error_code ec;
        for (const auto& d : fs::directory_iterator(store->root().dir(storage::Dir::Tmp), ec))
            if (d.path().filename().wstring().rfind(L"ghidra-", 0) == 0) ++n;
        return n;
    }
};

#define REQUIRE_GHIDRA(env) \
    if (!(env).usable) GTEST_SKIP() << "not validated: Ghidra 12.x with a matching JDK is not installed on this machine"

bool has(const std::vector<InspectionEvidence>& ev, const std::string& api) {
    return std::any_of(ev.begin(), ev.end(), [&](const auto& e) { return e.moduleName == api; });
}

TEST(DeepRealTest, AnalyzesTheGfxFixtureReadOnlyAndOffline) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path exe = env.copyFixture(L"nopdb", false);
    auto hashBefore = sha256FileHex(exe, {});
    ASSERT_TRUE(hashBefore.ok());
    const auto folderBefore = testing::fingerprintTree(exe.parent_path());

    GhidraAnalyzer analyzer(env.store->root(), env.options());
    auto r = analyzer.analyze(exe, hashBefore.value(), {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " | " << r.error().technicalDetail;
    const auto& out = r.value();
    EXPECT_FALSE(out.analysisIncomplete);
    EXPECT_TRUE(out.details["isolationVerified"].get<bool>()) << "Ghidra wrote to its per-user folders";
    EXPECT_TRUE(has(out.evidence, "HeapAlloc"));
    EXPECT_TRUE(has(out.evidence, "VirtualAlloc"));
    EXPECT_TRUE(has(out.evidence, "ReadFile"));
    EXPECT_TRUE(has(out.evidence, "CreateDXGIFactory1"));
    EXPECT_TRUE(has(out.evidence, "AcquireSRWLockExclusive"));
    EXPECT_TRUE(has(out.evidence, "WaitForSingleObject"));
    for (const auto& e : out.evidence) {
        EXPECT_EQ(e.source, "ghidra");
        EXPECT_FALSE(e.ruleId.empty());
    }
    EXPECT_EQ(sha256FileHex(exe, {}).value(), hashBefore.value());
    EXPECT_TRUE(testing::fingerprintTree(exe.parent_path()) == folderBefore) << "the analysed folder changed";
    EXPECT_EQ(env.ghidraTempDirs(), 0u) << "the private project folder was not removed: " << env.logText();
}

// A folder's files without Ghidra's empty "<language>.sla.lock" files, which any Ghidra leaves beside its processor
// definitions the first time it reads them.
std::map<std::string, testing::FileFingerprint> withoutLockFiles(const fs::path& dir) {
    auto files = testing::fingerprintTree(dir);
    std::erase_if(files, [](const auto& f) { return f.first.ends_with(".sla.lock") && f.second.size == 0; });
    std::erase_if(files, [](const auto& f) { return f.second.sha256.empty(); });   // folders
    return files;
}

// The copies that come with Ludoris alone (external\ghidra and external\jdk here), with nothing chosen and no other
// Ghidra or Java named in the environment. They must give the same result as a full installation and stay unwritten.
TEST(DeepRealTest, TheShippedGhidraAndJavaWorkWithNothingSetUp) {
    wchar_t self[1024];
    ASSERT_GT(GetModuleFileNameW(nullptr, self, 1024), 0u);
    const fs::path appDir = fs::path(self).parent_path();
    if (shippedGhidra(appDir).empty() || shippedJdk(appDir).empty())
        GTEST_SKIP() << "not validated: external\\ghidra and external\\jdk are missing (tools\\bootstrap-ghidra.ps1)";
    SetEnvironmentVariableW(L"GHIDRA_INSTALL_DIR", nullptr);
    SetEnvironmentVariableW(L"JAVA_HOME", nullptr);

    Env env;
    const fs::path exe = env.copyFixture(L"shipped", false);
    const auto hash = sha256FileHex(exe, {});
    ASSERT_TRUE(hash.ok());
    GhidraOptions options;
    options.appDirectory = appDir;
    const auto ghidraBefore = withoutLockFiles(shippedGhidra(appDir));
    const auto jdkBefore = withoutLockFiles(shippedJdk(appDir));

    GhidraAnalyzer analyzer(env.store->root(), options);
    std::string reason;
    ASSERT_EQ(analyzer.capabilityStatus(exe, reason), MetricStatus::Ok) << reason;
    auto r = analyzer.analyze(exe, hash.value(), {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " | " << r.error().technicalDetail;
    EXPECT_FALSE(r.value().analysisIncomplete);
    for (const char* api : {"HeapAlloc", "VirtualAlloc", "ReadFile", "CreateDXGIFactory1", "AcquireSRWLockExclusive", "WaitForSingleObject"})
        EXPECT_TRUE(has(r.value().evidence, api)) << api;
    EXPECT_TRUE(withoutLockFiles(shippedGhidra(appDir)) == ghidraBefore) << "Ghidra wrote into its own folder";
    EXPECT_TRUE(withoutLockFiles(shippedJdk(appDir)) == jdkBefore) << "Java wrote into its own folder";
}

// A game folder with characters outside this PC's code page: Java cannot be given its path, so a copy is analyzed.
TEST(DeepRealTest, AnalyzesAProgramInAFolderJavaCannotName) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path exe = env.copyFixture(L"game \u6e2c", true);
    if (fitsAnsiCodePage(exe.wstring())) GTEST_SKIP() << "this PC's code page has the character";
    const auto folderBefore = testing::fingerprintTree(exe.parent_path());
    GhidraAnalyzer analyzer(env.store->root(), env.options());
    auto r = analyzer.analyze(exe, sha256FileHex(exe, {}).value(), {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " | " << r.error().technicalDetail;
    EXPECT_TRUE(has(r.value().evidence, "HeapAlloc"));
    EXPECT_TRUE(has(r.value().evidence, "CreateDXGIFactory1"));
    EXPECT_TRUE(testing::fingerprintTree(exe.parent_path()) == folderBefore) << "the analysed folder changed";
    EXPECT_EQ(env.ghidraTempDirs(), 0u) << "the copy was not removed: " << env.logText();
}

TEST(DeepRealTest, WorksWithAndWithoutAPdbBesideTheProgram) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path withPdb = env.copyFixture(L"withpdb", true);
    GhidraAnalyzer analyzer(env.store->root(), env.options());
    auto hash = sha256FileHex(withPdb, {});
    ASSERT_TRUE(hash.ok());
    auto r = analyzer.analyze(withPdb, hash.value(), {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " | " << r.error().technicalDetail;
    EXPECT_TRUE(has(r.value().evidence, "HeapAlloc"));
    EXPECT_TRUE(r.value().details["isolationVerified"].get<bool>());
}

TEST(DeepRealTest, WorksWhenTheDataFolderPathHasADotElement) {
    // Ghidra rejects project paths with an element starting with '.', so the adapter must fall back to the system temp folder.
    Env env;
    REQUIRE_GHIDRA(env);
    auto dotted = storage::Store::open(env.dir.path() / L".dotted" / L"data");
    ASSERT_TRUE(dotted.ok());
    const fs::path exe = env.copyFixture(L"dotted", false);
    GhidraAnalyzer analyzer(dotted.value()->root(), env.options());
    auto hash = sha256FileHex(exe, {});
    ASSERT_TRUE(hash.ok());
    auto r = analyzer.analyze(exe, hash.value(), {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage << " | " << r.error().technicalDetail;
    EXPECT_TRUE(has(r.value().evidence, "HeapAlloc"));
    wchar_t tmp[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH, tmp);
    for (const auto& d : fs::directory_iterator(fs::path(std::wstring(tmp, n))))
        EXPECT_NE(d.path().filename().wstring().rfind(L"ludoris-ghidra-", 0), 0u) << "left behind: " << d.path().string();
}

TEST(DeepRealTest, CancelStopsTheToolAndCleansUp) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path exe = env.copyFixture(L"cancel", false);
    std::stop_source src;
    GhidraAnalyzer analyzer(env.store->root(), env.options());
    std::thread t([&] {
        Sleep(3000);
        src.request_stop();
    });
    auto r = analyzer.analyze(exe, std::string(64, 'a'), src.get_token());
    t.join();
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Canceled);
    EXPECT_EQ(env.ghidraTempDirs(), 0u);
}

TEST(DeepRealTest, TimeoutKillsTheToolAndReportsIt) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path exe = env.copyFixture(L"timeout", false);
    GhidraOptions o = env.options();
    o.timeout = std::chrono::seconds(2);
    GhidraAnalyzer analyzer(env.store->root(), o);
    auto r = analyzer.analyze(exe, std::string(64, 'a'), {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Timeout);
    EXPECT_EQ(env.ghidraTempDirs(), 0u);
}

TEST(DeepRealTest, EndToEndThroughTheInspectionService) {
    Env env;
    REQUIRE_GHIDRA(env);
    const fs::path exe = env.copyFixture(L"e2e", false);
    storage::ProfileService profiles(*env.store);
    storage::AddGameRequest req;
    req.path = exe;
    req.consentToSavePath = true;
    auto added = profiles.add(req);
    ASSERT_TRUE(added.ok()) << added.error().userMessage;

    GhidraAnalyzer analyzer(env.store->root(), env.options());
    InspectionService svc(*env.store, &analyzer);
    InspectOptions o;
    o.deep = true;
    o.confirmAuthorized = true;
    auto r = svc.inspect(added.value().profile->id, o);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_EQ(r.value().record.facts["deep"]["status"], "ok");
    EXPECT_TRUE(has(r.value().evidence, "HeapAlloc"));
    EXPECT_TRUE(std::any_of(r.value().evidence.begin(), r.value().evidence.end(), [](const auto& e) { return e.ruleId == "gfx.d3d12"; }));
    auto latest = svc.latest(added.value().profile->id);
    ASSERT_TRUE(latest.ok() && latest.value());
    EXPECT_EQ(latest.value()->evidence.size(), r.value().evidence.size());
}

}  // namespace
}  // namespace ludoris::inspection
