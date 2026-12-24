#include "../../src/inspection/inspection_service.h"
#include "../../src/platform/sha256.h"
#include "../../src/platform/uuid_gen.h"
#include "../../src/platform/file_identity.h"
#include "../../src/storage/preferences.h"
#include "../../src/storage/profile_service.h"
#include "../../src/storage/repositories.h"
#include "../support/pe_builder.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <fstream>

namespace ludoris::inspection {
namespace {

using storage::Store;
using testing::PeBuilder;
using testing::TempDir;
using testing::writeFile;

void writeBytes(const std::filesystem::path& p, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

PeBuilder gamePe(std::uint32_t salt = 0) {
    PeBuilder b;
    b.imports = {{"KERNEL32.dll", {"CreateFileW"}}, {"d3d12.dll", {"D3D12CreateDevice"}}};
    b.exeSalt = salt;
    return b;
}

struct FakeDeep final : IDeepAnalyzer {
    int calls = 0;
    MetricStatus capabilityStatus(const std::filesystem::path&, std::string&) const override { return MetricStatus::Ok; }
    Result<DeepOutcome> analyze(const std::filesystem::path&, const std::string&, std::stop_token) override {
        ++calls;
        InspectionEvidence e;
        e.id = newId<EvidenceTag>();
        e.area = EvidenceArea::ThreadApi;
        e.source = "ghidra";
        e.strength = EvidenceStrength::Weak;
        e.observed = "uses worker threads";
        e.ruleId = "deep.threads";
        e.ruleVersion = "1.0.0";
        e.conclusion = "The program creates threads.";
        e.explanation = "test";
        DeepOutcome o;
        o.evidence.push_back(e);
        return o;
    }
};

struct Env {
    TempDir dir{"inspect"};
    std::filesystem::path games = dir.path() / L"games";
    std::unique_ptr<Store> store;
    std::unique_ptr<storage::ProfileService> profiles;
    FakeDeep deep;
    std::unique_ptr<InspectionService> service;

    Env() {
        std::filesystem::create_directories(games);
        auto s = Store::open(dir.path() / L"data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        profiles = std::make_unique<storage::ProfileService>(*store);
        service = std::make_unique<InspectionService>(*store, &deep);
    }

    GameId addGame(const std::filesystem::path& exe, bool consent = true) {
        storage::AddGameRequest req;
        req.path = exe;
        req.consentToSavePath = consent;
        auto r = profiles->add(req);
        EXPECT_TRUE(r.ok());
        return r.value().profile->id;
    }
};

// A game update replaces the program: the same path holds a different file. Inspecting again is how the profile follows it.
TEST(InspectionServiceTest, InspectingAnUpdatedProgramMovesTheProfileToTheNewFile) {
    Env env;
    const auto exe = env.games / L"Up" / L"up.exe";
    writeBytes(exe, gamePe(1).build());
    const auto id = env.addGame(exe);
    ASSERT_TRUE(env.service->inspect(id, {}).ok());
    std::filesystem::rename(exe, env.games / L"Up" / L"up.previous");   // kept, so the new file cannot reuse its id
    writeBytes(exe, gamePe(2).build());
    ASSERT_EQ(env.profiles->validate(id).value().status, FileCheck::Changed);

    ASSERT_TRUE(env.service->inspect(id, {}).ok());
    EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available);
}

// Reinstalling a version seen before: the content matches an earlier build, the file on disk is new.
TEST(InspectionServiceTest, ReturningToAnEarlierVersionIsNotLeftMarkedAsChanged) {
    Env env;
    const auto exe = env.games / L"Back" / L"back.exe";
    writeBytes(exe, gamePe(1).build());
    const auto id = env.addGame(exe);
    const auto first = env.service->inspect(id, {});
    ASSERT_TRUE(first.ok());
    int moved = 0;
    const auto replaceWith = [&](std::uint32_t salt) {
        std::filesystem::rename(exe, env.games / L"Back" / (L"back." + std::to_wstring(moved++)));
        writeBytes(exe, gamePe(salt).build());
        std::filesystem::last_write_time(exe, std::filesystem::file_time_type::clock::now() + std::chrono::hours(moved));
    };
    for (const std::uint32_t salt : {2u, 1u, 1u}) {   // updated, rolled back, reinstalled
        replaceWith(salt);
        ASSERT_TRUE(env.service->inspect(id, {}).ok());
        EXPECT_EQ(env.profiles->validate(id).value().status, FileCheck::Available) << "version " << salt;
    }
    EXPECT_EQ(env.service->latest(id).value()->build.id, first.value().build.id) << "the same content is the same build";
}

TEST(InspectionServiceTest, InspectsAndPersistsEvidenceWithProvenance) {
    Env env;
    const auto exe = env.games / L"Space" / L"space.exe";
    writeBytes(exe, gamePe().build());
    writeBytes(env.games / L"Space" / L"nvngx_dlss.dll", {1, 2, 3});
    writeBytes(env.games / L"Space" / L"Space_Data" / L"x.assets", {4, 5});
    const GameId id = env.addGame(exe);

    auto r = env.service->inspect(id, {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    const auto& res = r.value();
    EXPECT_TRUE(res.record.status == InspectionStatus::Completed || res.record.status == InspectionStatus::Partial);
    EXPECT_FALSE(res.record.historical);
    ASSERT_TRUE(res.build.sha256.has_value());
    EXPECT_EQ(res.build.architecture, "x64");
    EXPECT_EQ(res.build.inspectedPath.has_value(), true);   // path consent was given
    bool d3d12 = false, dlss = false, hash = false, sign = false;
    for (const auto& e : res.evidence) {
        EXPECT_FALSE(e.ruleId.empty());
        EXPECT_FALSE(e.ruleVersion.empty());
        EXPECT_FALSE(e.source.empty());
        EXPECT_FALSE(e.conclusion.empty());
        d3d12 = d3d12 || e.ruleId == "gfx.d3d12";
        dlss = dlss || e.ruleId == "up.dlss";
        hash = hash || e.ruleId == "identity.sha256";
        sign = sign || e.ruleId == "signing.authenticode";
    }
    EXPECT_TRUE(d3d12 && dlss && hash && sign);

    const auto& facts = res.record.facts;
    EXPECT_EQ(facts["file"]["sha256"], *res.build.sha256);
    EXPECT_EQ(facts["summary"]["engine"]["status"], "likely");
    EXPECT_FALSE(facts.dump().find("bottleneck") != std::string::npos);
    // The facts never carry the install path.
    EXPECT_EQ(facts.dump().find("games"), std::string::npos);

    auto latest = env.service->latest(id);
    ASSERT_TRUE(latest.ok());
    ASSERT_TRUE(latest.value().has_value());
    EXPECT_EQ(latest.value()->record.id, res.record.id);
    EXPECT_EQ(latest.value()->evidence.size(), res.evidence.size());

    auto filtered = env.service->evidence(res.record.id, EvidenceFilter{EvidenceArea::GraphicsApi});
    ASSERT_TRUE(filtered.ok());
    ASSERT_FALSE(filtered.value().empty());
    for (const auto& e : filtered.value()) EXPECT_EQ(e.area, EvidenceArea::GraphicsApi);
}

TEST(InspectionServiceTest, DoesNotModifyTheGameFolderOrTheExecutableTimes) {
    Env env;
    const auto exe = env.games / L"G" / L"g.exe";
    writeBytes(exe, gamePe().build());
    writeBytes(env.games / L"G" / L"data.pak", {9, 9, 9});
    const GameId id = env.addGame(exe);
    const auto before = testing::fingerprintTree(env.games);
    auto idBefore = queryFileIdentity(exe);
    ASSERT_TRUE(idBefore.ok());
    ASSERT_TRUE(env.service->inspect(id, {}).ok());
    ASSERT_TRUE(env.service->inspect(id, {}).ok());
    EXPECT_EQ(testing::fingerprintTree(env.games).size(), before.size());
    EXPECT_TRUE(testing::fingerprintTree(env.games) == before);
    auto idAfter = queryFileIdentity(exe);
    ASSERT_TRUE(idAfter.ok());
    EXPECT_EQ(idAfter.value().lastWriteFiletime, idBefore.value().lastWriteFiletime);
    EXPECT_EQ(idAfter.value().creationFiletime, idBefore.value().creationFiletime);
    EXPECT_EQ(idAfter.value().size, idBefore.value().size);
}

TEST(InspectionServiceTest, SameContentReusesBuildAndChangedContentMakesANewOne) {
    Env env;
    const auto exe = env.games / L"G" / L"g.exe";
    writeBytes(exe, gamePe(1).build());
    const GameId id = env.addGame(exe);
    auto a = env.service->inspect(id, {});
    ASSERT_TRUE(a.ok());
    auto a2 = env.service->inspect(id, {});
    ASSERT_TRUE(a2.ok());
    EXPECT_EQ(a2.value().build.id, a.value().build.id);
    EXPECT_EQ(a2.value().build.inspectionRevision, 2);

    writeBytes(exe, gamePe(2).build());   // patched build
    auto b = env.service->inspect(id, {});
    ASSERT_TRUE(b.ok());
    EXPECT_NE(b.value().build.id, a.value().build.id);
    EXPECT_NE(*b.value().build.sha256, *a.value().build.sha256);

    auto latest = env.service->latest(id);
    ASSERT_TRUE(latest.ok() && latest.value());
    EXPECT_EQ(latest.value()->record.id, b.value().record.id);
    // The older inspections are kept, flagged historical.
    auto g = env.store->lock();
    auto n = g.db().scalarInt("SELECT COUNT(*) FROM inspections WHERE historical = 1;");
    ASSERT_TRUE(n.ok());
    EXPECT_EQ(n.value(), 2);
    auto total = g.db().scalarInt("SELECT COUNT(*) FROM inspections;");
    EXPECT_EQ(total.value(), 3);
}

TEST(InspectionServiceTest, NonPeFileIsRecordedAsFailedWithAReason) {
    Env env;
    const auto exe = env.games / L"S" / L"launcher.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);
    writeBytes(exe, std::vector<std::uint8_t>(300, 'x'));   // the file is replaced by something that is not a program
    auto r = env.service->inspect(id, {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_EQ(r.value().record.status, InspectionStatus::Failed);
    EXPECT_EQ(r.value().record.facts["pe"]["status"], "unreadable");
    EXPECT_EQ(r.value().record.facts["pe"]["errorCode"], "unsupported_format");
    EXPECT_FALSE(r.value().build.architecture.has_value());   // missing, not guessed
    EXPECT_EQ(r.value().record.facts["summary"]["engine"]["status"], "unknown");
}

TEST(InspectionServiceTest, MissingFileIsAnExplicitError) {
    Env env;
    const auto exe = env.games / L"M" / L"m.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);
    std::filesystem::remove(exe);
    auto r = env.service->inspect(id, {});
    ASSERT_FALSE(r.ok());
    EXPECT_TRUE(r.error().code == ErrorCode::NotFound || r.error().code == ErrorCode::IoError);
    auto latest = env.service->latest(id);
    ASSERT_TRUE(latest.ok());
    EXPECT_FALSE(latest.value().has_value());   // nothing fabricated
}

TEST(InspectionServiceTest, NoSavedPathNeedsAnOverrideAndStoresNoPath) {
    Env env;
    const auto exe = env.games / L"P" / L"p.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe, /*consent=*/false);
    auto none = env.service->inspect(id, {});
    ASSERT_FALSE(none.ok());
    EXPECT_EQ(none.error().code, ErrorCode::InvalidArgument);

    InspectOptions o;
    o.pathOverride = exe;
    auto r = env.service->inspect(id, o);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_FALSE(r.value().build.inspectedPath.has_value());
    auto g = env.store->lock();
    auto paths = g.db().scalarInt("SELECT COUNT(*) FROM game_builds WHERE inspected_path IS NOT NULL;");
    EXPECT_EQ(paths.value(), 0);
}

TEST(InspectionServiceTest, NoHashMatchesBySizeAndTimeAndSaysSo) {
    Env env;
    const auto exe = env.games / L"N" / L"n.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);
    InspectOptions o;
    o.hash = false;
    auto a = env.service->inspect(id, o);
    ASSERT_TRUE(a.ok());
    EXPECT_FALSE(a.value().build.sha256.has_value());
    EXPECT_EQ(a.value().record.facts["file"]["sha256Status"], "not_collected");
    for (const auto& e : a.value().evidence) EXPECT_NE(e.ruleId, "identity.sha256");
    auto b = env.service->inspect(id, o);
    ASSERT_TRUE(b.ok());
    EXPECT_EQ(b.value().build.id, a.value().build.id);
}

TEST(InspectionServiceTest, NoFolderScanSkipsFileEvidence) {
    Env env;
    const auto exe = env.games / L"F" / L"f.exe";
    writeBytes(exe, gamePe().build());
    writeBytes(env.games / L"F" / L"nvngx_dlss.dll", {1});
    const GameId id = env.addGame(exe);
    InspectOptions o;
    o.folderScan = false;
    auto r = env.service->inspect(id, o);
    ASSERT_TRUE(r.ok());
    for (const auto& e : r.value().evidence) EXPECT_NE(e.source, "file_scan");
    EXPECT_EQ(r.value().record.facts["folder"]["status"], "not_collected");
}

TEST(InspectionServiceTest, CancelStopsBeforeAnythingIsStored) {
    Env env;
    const auto exe = env.games / L"C" / L"c.exe";
    auto bytes = gamePe().build();
    bytes.resize(48 * 1024 * 1024, 0x5A);   // enough chunks for a mid-hash cancel
    writeBytes(exe, bytes);
    const GameId id = env.addGame(exe);

    std::stop_source src;
    InspectOptions o;
    o.onHashProgress = [&](std::uint64_t done, std::uint64_t) {
        if (done > 4 * 1024 * 1024) src.request_stop();
    };
    auto r = env.service->inspect(id, o, src.get_token());
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Canceled);
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM inspections;").value(), 0);
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM game_builds;").value(), 0);

}

TEST(InspectionServiceTest, AlreadyCanceledTokenStopsImmediately) {
    Env env;
    const auto exe = env.games / L"C2" / L"c.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);
    std::stop_source pre;
    pre.request_stop();
    auto r = env.service->inspect(id, {}, pre.get_token());
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Canceled);
}

TEST(InspectionServiceTest, DeferredWhileACaptureIsActive) {
    Env env;
    const auto exe = env.games / L"D" / L"d.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);

    FILETIME c, e, k, u;
    ASSERT_TRUE(GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u));
    storage::SessionRow s;
    s.id = newId<SessionTag>();
    s.gameId = id;
    s.state = CaptureState::Recording;
    s.ownerPid = static_cast<std::int64_t>(GetCurrentProcessId());
    s.ownerCreationFiletime = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    s.createdUtc = s.updatedUtc = UtcMicros(10);
    {
        auto g = env.store->lock();
        ASSERT_TRUE(storage::sessions::insert(g.db(), s).ok());
    }
    auto r = env.service->inspect(id, {});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Deferred);

    // The user may switch the pause off.
    storage::PreferenceService prefs(*env.store);
    ASSERT_TRUE(prefs.set("background.pause_analysis_during_play", false).ok());
    EXPECT_TRUE(env.service->inspect(id, {}).ok());
}

TEST(InspectionServiceTest, DeepAnalysisRefusalRules) {
    Env env;
    const auto exe = env.games / L"Z" / L"z.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);

    InspectOptions o;
    o.deep = true;
    auto unconfirmed = env.service->inspect(id, o);
    ASSERT_FALSE(unconfirmed.ok());
    EXPECT_EQ(unconfirmed.error().code, ErrorCode::InvalidArgument);
    EXPECT_EQ(env.deep.calls, 0);

    o.confirmAuthorized = true;
    auto ok = env.service->inspect(id, o);
    ASSERT_TRUE(ok.ok()) << ok.error().userMessage;
    EXPECT_EQ(env.deep.calls, 1);
    EXPECT_EQ(ok.value().record.facts["deep"]["status"], "ok");
    EXPECT_TRUE(std::any_of(ok.value().evidence.begin(), ok.value().evidence.end(), [](const auto& e) { return e.source == "ghidra"; }));

    o.hash = false;
    auto noHash = env.service->inspect(id, o);
    ASSERT_TRUE(noHash.ok());
    EXPECT_EQ(noHash.value().record.facts["deep"]["status"], "refused");
    EXPECT_EQ(env.deep.calls, 1);

    // Protected build: refused.
    PeBuilder prot = gamePe();
    prot.extraSections = {"UPX0"};
    const auto exe2 = env.games / L"Z2" / L"z2.exe";
    writeBytes(exe2, prot.build());
    const GameId id2 = env.addGame(exe2);
    o.hash = true;
    auto p = env.service->inspect(id2, o);
    ASSERT_TRUE(p.ok());
    EXPECT_EQ(p.value().record.facts["deep"]["status"], "refused");
    EXPECT_EQ(p.value().record.status, InspectionStatus::Partial);
    EXPECT_EQ(env.deep.calls, 1);

    // No analyzer installed.
    InspectionService bare(*env.store, nullptr);
    auto unsupported = bare.inspect(id, o);
    ASSERT_FALSE(unsupported.ok());
    EXPECT_EQ(unsupported.error().code, ErrorCode::Unsupported);
}

TEST(InspectionServiceTest, LongAndUnicodePaths) {
    Env env;
    std::filesystem::path folder = env.games / L"\u6E38\u620F \u00FC\u00E9";
    std::wstring seg(60, L'a');
    for (int i = 0; i < 5; ++i) folder /= seg;   // well beyond MAX_PATH
    const auto exe = std::filesystem::path(L"\\\\?\\" + (folder / L"\u30B2\u30FC\u30E0.exe").wstring());
    writeBytes(exe, gamePe().build());
    storage::AddGameRequest req;
    req.path = exe;
    req.consentToSavePath = true;
    auto added = env.profiles->add(req);
    ASSERT_TRUE(added.ok()) << added.error().userMessage;
    auto r = env.service->inspect(added.value().profile->id, {});
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_TRUE(r.value().build.sha256.has_value());
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(L"\\\\?\\" + (env.games / L"\u6E38\u620F \u00FC\u00E9").wstring()), ec);
}

struct DenyRead {
    std::filesystem::path file;
    std::string who;
    bool applied = false;
    DenyRead(const std::filesystem::path& f) : file(f) {
        char buf[256];
        FILE* p = _popen("whoami", "r");
        if (p) {
            if (fgets(buf, sizeof buf, p)) who = buf;
            _pclose(p);
        }
        while (!who.empty() && (who.back() == '\n' || who.back() == '\r')) who.pop_back();
        if (!who.empty()) applied = std::system(("icacls \"" + f.string() + "\" /deny \"" + who + ":(R)\" >nul 2>&1").c_str()) == 0;
    }
    ~DenyRead() {
        if (applied) std::system(("icacls \"" + file.string() + "\" /remove:d \"" + who + "\" >nul 2>&1").c_str());
    }
};

TEST(InspectionServiceTest, AccessDeniedFileIsReportedNotFabricated) {
    Env env;
    const auto exe = env.games / L"A" / L"a.exe";
    writeBytes(exe, gamePe().build());
    const GameId id = env.addGame(exe);
    DenyRead deny(exe);
    if (!deny.applied) GTEST_SKIP() << "could not apply a deny ACE on this machine";
    auto r = env.service->inspect(id, {});
    ASSERT_FALSE(r.ok());
    EXPECT_TRUE(r.error().code == ErrorCode::Denied || r.error().code == ErrorCode::IoError) << toString(r.error().code);
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM inspections;").value(), 0);
}

TEST(InspectionServiceTest, FolderScanLimitsAreReportedAsPartial) {
    Env env;
    const auto exe = env.games / L"L" / L"l.exe";
    writeBytes(exe, gamePe().build());
    for (int i = 0; i < 30; ++i) writeBytes(env.games / L"L" / (L"f" + std::to_wstring(i) + L".bin"), {1});
    const GameId id = env.addGame(exe);
    InspectOptions o;
    o.folderLimits.maxEntries = 10;
    auto r = env.service->inspect(id, o);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().record.status, InspectionStatus::Partial);
    EXPECT_EQ(r.value().record.facts["folder"]["truncated"], true);
}

TEST(FolderScanTest, SkipsReparsePointsAndHonorsDepthAndCancel) {
    TempDir dir("scan");
    writeBytes(dir.path() / L"a" / L"b" / L"c" / L"d" / L"e" / L"deep.dll", {1});
    writeBytes(dir.path() / L"top.pak", {1, 2});
    std::filesystem::create_directories(dir.path() / L"outside");
    writeBytes(dir.path() / L"outside" / L"secret.dll", {1});
    std::filesystem::create_directories(dir.path() / L"root");
    ASSERT_TRUE(testing::makeJunction(dir.path() / L"root" / L"link", dir.path() / L"outside"));
    writeBytes(dir.path() / L"root" / L"ok.dll", {1});

    auto r = scanInstallFolder(dir.path() / L"root", {}, {});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().reparsePointsSkipped, 1);
    for (const auto& e : r.value().entries) EXPECT_EQ(e.relPath.find("secret"), std::string::npos);

    FolderScanLimits shallow;
    shallow.maxDepth = 2;
    auto d = scanInstallFolder(dir.path(), shallow, {});
    ASSERT_TRUE(d.ok());
    for (const auto& e : d.value().entries) EXPECT_EQ(e.relPath.find("deep.dll"), std::string::npos);
    EXPECT_EQ(d.value().archives.count, 1);

    std::stop_source s;
    s.request_stop();
    auto c = scanInstallFolder(dir.path(), {}, s.get_token());
    ASSERT_TRUE(c.ok());
    EXPECT_TRUE(c.value().canceled);

    auto missing = scanInstallFolder(dir.path() / L"nope", {}, {});
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, ErrorCode::NotFound);
}

}  // namespace
}  // namespace ludoris::inspection
