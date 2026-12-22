#include "../../src/platform/file_identity.h"
#include "../../src/storage/maintenance.h"
#include "../../src/storage/store.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

namespace ludoris::storage {
namespace {

using testing::TempDir;
using testing::writeText;

struct Env {
    TempDir dir{"maint"};
    std::filesystem::path data = dir.path() / L"data";
    std::filesystem::path outside = dir.path() / L"outside";
    std::unique_ptr<Store> store;

    Env() {
        std::filesystem::create_directories(outside);
        auto s = Store::open(data);
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
    }

    GameId addGame(const std::string& name) {
        GameRow r;
        r.profile.id = newId<GameTag>();
        r.profile.displayName = name;
        r.profile.availability = Availability::PathNotSaved;
        r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
        r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), r).ok());
        return r.profile.id;
    }

    SessionId addSession(const GameId& game, CaptureState state, std::optional<std::int64_t> ownerPid = std::nullopt,
                         std::optional<std::int64_t> ownerCreation = std::nullopt) {
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = state;
        s.ownerPid = ownerPid;
        s.ownerCreationFiletime = ownerCreation;
        s.createdUtc = s.updatedUtc = UtcMicros(10);
        auto g = store->lock();
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        return s.id;
    }
};

// ---------- OwnedPath / DataRoot ----------

TEST(OwnedPathTest, AcceptsPathsUnderTheRootAndRejectsEscapes) {
    Env env;
    const DataRoot& root = env.store->root();
    EXPECT_TRUE(root.resolve("cache/a/b.txt").ok());
    EXPECT_TRUE(root.resolve(root.root() / L"cache" / L"x.bin").ok());
    EXPECT_EQ(root.resolve("cache/a/b.txt").value().relativeUtf8(), "cache/a/b.txt");

    const char* bad[] = {"..\\outside", "cache/../../outside", "cache/../..", "C:\\Windows\\System32\\drivers\\etc\\hosts",
                         "\\\\?\\C:\\Windows", "\\\\.\\PhysicalDrive0", "\\\\server\\share\\x", "/rooted/without/drive",
                         "cache/CON", "cache/nul.txt", "cache/file.txt:stream", "cache/trailingdot.", "cache/trailingspace ",
                         "cache/we?ird", "", "."};
    for (const char* p : bad) {
        auto r = root.resolve(p);
        EXPECT_FALSE(r.ok()) << "should reject: " << p;
        if (!r.ok()) EXPECT_EQ(r.error().code, ErrorCode::PathUnsafe) << p;
    }
    // The root itself and siblings sharing a name prefix are not "inside".
    EXPECT_FALSE(root.resolve(root.root()).ok());
    EXPECT_FALSE(root.resolve(root.root().native() + L"-sibling\\x").ok());
}

TEST(OwnedPathTest, RejectsJunctionEscape) {
    Env env;
    const DataRoot& root = env.store->root();
    writeText(env.outside / L"secret.txt", "do not delete");
    const auto link = root.root() / L"cache" / L"escape";
    ASSERT_TRUE(testing::makeJunction(link, env.outside)) << "junction creation needs no elevation";

    EXPECT_EQ(root.resolve("cache/escape").error().code, ErrorCode::PathUnsafe);
    EXPECT_EQ(root.resolve("cache/escape/secret.txt").error().code, ErrorCode::PathUnsafe);
    // removeTree/removeFile cannot be reached with such a path: resolve() is the only way to build an OwnedPath.
    auto owned = root.resolve("cache/ok.txt");
    ASSERT_TRUE(owned.ok());

    // Sanity: the junction really does lead outside.
    EXPECT_TRUE(std::filesystem::exists(link / L"secret.txt"));
    EXPECT_TRUE(isReparsePoint(link));
    testing::removeJunction(link);
    EXPECT_TRUE(std::filesystem::exists(env.outside / L"secret.txt"));
}

TEST(OwnedPathTest, TreeRemovalWorksBeyondMaxPath) {
    Env env;
    std::filesystem::path deep = env.store->root().dir(Dir::Tmp) / L"deep-tree";
    for (int i = 0; i < 8; ++i) deep /= std::wstring(40, L'd');   // far beyond 260 characters
    const std::wstring extended = L"\\\\?\\" + deep.wstring();
    std::filesystem::create_directories(std::filesystem::path(extended));
    testing::writeFile(std::filesystem::path(extended) / L"leaf.class", {1, 2, 3});
    ASSERT_GT(deep.wstring().size(), 260u);

    auto owned = env.store->root().resolve(env.store->root().dir(Dir::Tmp) / L"deep-tree");
    ASSERT_TRUE(owned.ok());
    auto measured = env.store->root().measure(owned.value());
    ASSERT_TRUE(measured.ok());
    EXPECT_EQ(measured.value().files, 1);
    auto removed = env.store->root().removeTree(owned.value());
    ASSERT_TRUE(removed.ok()) << removed.error().technicalDetail;
    EXPECT_EQ(removed.value().files, 1);
    EXPECT_FALSE(std::filesystem::exists(std::filesystem::path(L"\\\\?\\" + (env.store->root().dir(Dir::Tmp) / L"deep-tree").wstring())));
}

TEST(OwnedPathTest, TreeRemovalNeverFollowsLinks) {
    Env env;
    const DataRoot& root = env.store->root();
    writeText(env.outside / L"secret.txt", "do not delete");
    writeText(env.outside / L"nested" / L"deep.txt", "also keep");
    writeText(root.root() / L"cache" / L"real.txt", "12345");
    ASSERT_TRUE(testing::makeJunction(root.root() / L"cache" / L"linked", env.outside));

    auto owned = root.resolve("cache");
    ASSERT_TRUE(owned.ok());
    auto cleared = root.clearDirectory(owned.value());
    ASSERT_TRUE(cleared.ok()) << cleared.error().technicalDetail;
    EXPECT_EQ(cleared.value().links, 1);
    EXPECT_GE(cleared.value().files, 1);
    EXPECT_FALSE(std::filesystem::exists(root.root() / L"cache" / L"linked"));
    EXPECT_FALSE(std::filesystem::exists(root.root() / L"cache" / L"real.txt"));
    EXPECT_TRUE(std::filesystem::exists(env.outside / L"secret.txt")) << "link target must survive";
    EXPECT_TRUE(std::filesystem::exists(env.outside / L"nested" / L"deep.txt"));
}

TEST(OwnedPathTest, ReadOnlyFilesAreDeletable) {
    Env env;
    const DataRoot& root = env.store->root();
    const auto f = root.root() / L"tmp" / L"ro.txt";
    writeText(f, "x");
    SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_READONLY);
    auto owned = root.resolve("tmp/ro.txt");
    ASSERT_TRUE(owned.ok());
    EXPECT_TRUE(root.removeFile(owned.value()).ok());
    EXPECT_FALSE(std::filesystem::exists(f));
}

TEST(DataRootTest, DefaultsAndCustomRootsCreateTheStandardLayout) {
    TempDir dir("layout");
    auto root = DataRoot::open(dir.path() / L"nested" / L"root");
    ASSERT_TRUE(root.ok());
    for (Dir d : {Dir::Db, Dir::SessionsStaging, Dir::SessionsCommitted, Dir::Artwork, Dir::Cache, Dir::Logs, Dir::Tmp, Dir::Exports})
        EXPECT_TRUE(std::filesystem::is_directory(root.value().dir(d)));
    // Opening without create does not create anything.
    auto none = DataRoot::open(dir.path() / L"absent", false);
    EXPECT_FALSE(none.ok());
}

// ---------- artifacts ----------

TEST(ArtifactTest, RegisterVerifyAndDetectTampering) {
    Env env;
    const auto gid = env.addGame("Art");
    const auto sid = env.addSession(gid, CaptureState::Completed);
    const auto dir = env.data / L"sessions" / L"committed" / fromUtf8(sid.toString());
    writeText(dir / L"a.bin", "alpha alpha alpha");
    writeText(dir / L"b.bin", "beta beta");
    writeText(dir / L"c.bin", "gamma");
    ArtifactService arts(*env.store);
    const std::string base = "sessions/committed/" + sid.toString() + "/";
    auto a = arts.registerFile(sid, base + "a.bin", ArtifactKind::FrameChunk, ArtifactRetention::Keep);
    auto b = arts.registerFile(sid, base + "b.bin", ArtifactKind::SensorChunk, ArtifactRetention::Keep);
    auto c = arts.registerFile(sid, base + "c.bin", ArtifactKind::Other, ArtifactRetention::Ephemeral);
    ASSERT_TRUE(a.ok() && b.ok() && c.ok());
    EXPECT_EQ(a.value().byteSize, 17);
    EXPECT_EQ(a.value().sha256, sha256Hex("alpha alpha alpha").value());
    EXPECT_EQ(arts.registerFile(sid, base + "a.bin", ArtifactKind::Other, ArtifactRetention::Keep).error().code, ErrorCode::AlreadyExists);
    EXPECT_EQ(arts.registerFile(sid, base + "nope.bin", ArtifactKind::Other, ArtifactRetention::Keep).error().code, ErrorCode::NotFound);
    EXPECT_EQ(arts.registerFile(sid, "../../escape.bin", ArtifactKind::Other, ArtifactRetention::Keep).error().code, ErrorCode::PathUnsafe);

    EXPECT_TRUE(arts.verifyAll().value().empty());
    writeText(dir / L"a.bin", "alpha alpha alphA");           // same size, different content
    writeText(dir / L"b.bin", "beta");                         // different size
    std::filesystem::remove(dir / L"c.bin");                   // gone
    auto issues = arts.verifyAll();
    ASSERT_TRUE(issues.ok());
    std::map<std::string, std::string> problems;
    for (const auto& i : issues.value()) problems[i.relpath] = i.problem;
    EXPECT_EQ(problems[base + "a.bin"], "hash_mismatch");
    EXPECT_EQ(problems[base + "b.bin"], "size_mismatch");
    EXPECT_EQ(problems[base + "c.bin"], "missing");
}

// ---------- maintenance ----------

TEST(MaintenanceTest, UsageReportsBytesPerCategory) {
    Env env;
    writeText(env.data / L"cache" / L"a.bin", std::string(1000, 'a'));
    writeText(env.data / L"logs" / L"x.log", std::string(10, 'a'));
    writeText(env.data / L"sessions" / L"committed" / L"s1" / L"f.bin", std::string(500, 'a'));
    env.addGame("One");
    MaintenanceService maint(*env.store);
    auto u = maint.usage();
    ASSERT_TRUE(u.ok());
    EXPECT_EQ(u.value().categories["cache"].bytes, 1000);
    EXPECT_EQ(u.value().categories["sessions_committed"].bytes, 500);
    EXPECT_GE(u.value().categories["database"].bytes, 4096);
    EXPECT_EQ(u.value().games, 1);
    EXPECT_GE(u.value().totalBytes, 1510);
}

TEST(MaintenanceTest, PurgeIsDryRunUntilConfirmedAndStaysInsideTheRoot) {
    Env env;
    writeText(env.data / L"cache" / L"a.bin", std::string(1000, 'a'));
    writeText(env.data / L"cache" / L"sub" / L"b.bin", std::string(200, 'b'));
    writeText(env.data / L"tmp" / L"t.tmp", "t");
    writeText(env.outside / L"secret.txt", "outside the root");
    ASSERT_TRUE(testing::makeJunction(env.data / L"cache" / L"linked", env.outside));

    MaintenanceService maint(*env.store);
    auto dry = maint.purge(PurgeScope::Cache, false);
    ASSERT_TRUE(dry.ok());
    EXPECT_FALSE(dry.value().executed);
    EXPECT_EQ(dry.value().bytes, 1200);
    EXPECT_TRUE(std::filesystem::exists(env.data / L"cache" / L"a.bin")) << "dry run deletes nothing";

    auto real = maint.purge(PurgeScope::Cache, true);
    ASSERT_TRUE(real.ok()) << real.error().technicalDetail;
    EXPECT_TRUE(real.value().executed);
    EXPECT_EQ(real.value().bytes, 1200);
    EXPECT_FALSE(std::filesystem::exists(env.data / L"cache" / L"a.bin"));
    EXPECT_FALSE(std::filesystem::exists(env.data / L"cache" / L"linked"));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"cache"));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"tmp" / L"t.tmp")) << "other categories untouched";
    EXPECT_TRUE(std::filesystem::exists(env.outside / L"secret.txt")) << "nothing outside the data root is touched";

    // The purge is recorded as an operation.
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarText("SELECT status FROM operations WHERE kind = 'purge:cache';").value(), "succeeded");
}

TEST(MaintenanceTest, PurgeSessionsAndEverythingPreserveSettingsAndOutsideFiles) {
    Env env;
    const auto gid = env.addGame("Purge Me");
    const auto sid = env.addSession(gid, CaptureState::Completed);
    const auto sdir = env.data / L"sessions" / L"committed" / fromUtf8(sid.toString());
    writeText(sdir / L"f.bin", "frames");
    (void)ArtifactService(*env.store).registerFile(sid, "sessions/committed/" + sid.toString() + "/f.bin", ArtifactKind::FrameChunk, ArtifactRetention::Keep);
    writeText(env.outside / L"keep.txt", "keep");
    {
        auto g = env.store->lock();
        ASSERT_TRUE(g.db().exec("INSERT INTO preferences VALUES('layout.view','\"list\"',1);").ok());
    }
    MaintenanceService maint(*env.store);
    auto sessionsOnly = maint.purge(PurgeScope::Sessions, true);
    ASSERT_TRUE(sessionsOnly.ok()) << sessionsOnly.error().technicalDetail;
    EXPECT_EQ(sessionsOnly.value().sessions, 1);
    EXPECT_FALSE(std::filesystem::exists(sdir));
    {
        auto g = env.store->lock();
        EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM games;").value(), 1) << "profiles survive a sessions purge";
        EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM sessions;").value(), 0);
    }
    auto everything = maint.purge(PurgeScope::Everything, true);
    ASSERT_TRUE(everything.ok());
    EXPECT_EQ(everything.value().games, 1);
    auto g = env.store->lock();
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM games;").value(), 0);
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM preferences;").value(), 1) << "preferences are kept";
    EXPECT_TRUE(std::filesystem::exists(env.outside / L"keep.txt"));
}

TEST(MaintenanceTest, PurgeRefusedWhileACaptureIsActive) {
    Env env;
    const auto gid = env.addGame("Live");
    FILETIME c{}, e{}, k{}, u{};
    ASSERT_TRUE(GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u));
    const std::int64_t creation = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    env.addSession(gid, CaptureState::Recording, static_cast<std::int64_t>(GetCurrentProcessId()), creation);
    writeText(env.data / L"cache" / L"a.bin", "keep me");

    MaintenanceService maint(*env.store);
    EXPECT_TRUE(maint.captureActive().value());
    auto r = maint.purge(PurgeScope::Cache, true);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::SessionConflict);
    EXPECT_TRUE(std::filesystem::exists(env.data / L"cache" / L"a.bin"));
    // Even a dry run is refused: the answer would be misleading while data is being written.
    EXPECT_FALSE(maint.purge(PurgeScope::Everything, false).ok());
}

TEST(MaintenanceTest, StaleInFlightSessionIsMarkedInterruptedNeverCompleted) {
    Env env;
    const auto gid = env.addGame("Crashy");
    const auto noOwner = env.addSession(gid, CaptureState::Recording);
    const auto deadOwner = env.addSession(gid, CaptureState::Finalizing, 0x7FFFFF00, 12345);
    const auto done = env.addSession(gid, CaptureState::Completed);
    writeText(env.data / L"sessions" / L"staging" / fromUtf8(noOwner.toString()) / L"spool.bin", "partial data");

    MaintenanceService maint(*env.store);
    EXPECT_FALSE(maint.captureActive().value()) << "no live owner, so nothing is active";
    auto rec = maint.recoverOrphans(false);
    ASSERT_TRUE(rec.ok()) << rec.error().technicalDetail;
    EXPECT_EQ(rec.value().sessionsMarkedInterrupted, 2);
    auto g = env.store->lock();
    EXPECT_EQ(sessions::get(g.db(), noOwner).value().state, CaptureState::Interrupted);
    EXPECT_EQ(sessions::get(g.db(), deadOwner).value().state, CaptureState::Interrupted);
    EXPECT_EQ(sessions::get(g.db(), done).value().state, CaptureState::Completed);
    EXPECT_TRUE(std::filesystem::exists(env.data / L"sessions" / L"staging" / fromUtf8(noOwner.toString()) / L"spool.bin"))
        << "an interrupted session keeps its staged data";
}

TEST(MaintenanceTest, OrphanDirectoriesAreReportedAndRemovedOnlyWhenAsked) {
    Env env;
    const auto gid = env.addGame("Orphans");
    const auto known = env.addSession(gid, CaptureState::Completed);
    const std::string orphanA = newUuid().toString();
    const std::string orphanB = newUuid().toString();
    writeText(env.data / L"sessions" / L"staging" / fromUtf8(orphanA) / L"x.tmp", "x");
    writeText(env.data / L"sessions" / L"committed" / fromUtf8(orphanB) / L"y.bin", "y");
    writeText(env.data / L"sessions" / L"committed" / fromUtf8(known.toString()) / L"ok.bin", "z");
    writeText(env.data / L"sessions" / L"staging" / L"not-a-session" / L"w.tmp", "w");

    MaintenanceService maint(*env.store);
    auto report = maint.recoverOrphans(false);
    ASSERT_TRUE(report.ok());
    EXPECT_EQ(report.value().orphanStagingDirsFound, 1);
    EXPECT_EQ(report.value().orphanCommittedDirsFound, 1);
    EXPECT_EQ(report.value().orphanStagingDirsRemoved, 0);
    EXPECT_TRUE(std::filesystem::exists(env.data / L"sessions" / L"staging" / fromUtf8(orphanA)));
    EXPECT_FALSE(report.value().notes.empty()) << "unrecognized folders are noted, not deleted";

    auto removed = maint.recoverOrphans(true);
    ASSERT_TRUE(removed.ok());
    EXPECT_EQ(removed.value().orphanStagingDirsRemoved, 1);
    EXPECT_EQ(removed.value().orphanCommittedDirsRemoved, 1);
    EXPECT_FALSE(std::filesystem::exists(env.data / L"sessions" / L"staging" / fromUtf8(orphanA)));
    EXPECT_FALSE(std::filesystem::exists(env.data / L"sessions" / L"committed" / fromUtf8(orphanB)));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"sessions" / L"committed" / fromUtf8(known.toString()) / L"ok.bin"));
    EXPECT_TRUE(std::filesystem::exists(env.data / L"sessions" / L"staging" / L"not-a-session" / L"w.tmp"));
}

TEST(MaintenanceTest, RecoveryMarksMissingArtifactsWithoutDeletingRows) {
    Env env;
    const auto gid = env.addGame("Missing Art");
    const auto sid = env.addSession(gid, CaptureState::Completed);
    const auto f = env.data / L"sessions" / L"committed" / fromUtf8(sid.toString()) / L"gone.bin";
    writeText(f, "data");
    ArtifactService arts(*env.store);
    auto row = arts.registerFile(sid, "sessions/committed/" + sid.toString() + "/gone.bin", ArtifactKind::FrameChunk, ArtifactRetention::Keep);
    ASSERT_TRUE(row.ok());
    std::filesystem::remove(f);
    MaintenanceService maint(*env.store);
    auto rec = maint.recoverOrphans(false);
    ASSERT_TRUE(rec.ok());
    EXPECT_EQ(rec.value().artifactsMarkedMissing, 1);
    auto g = env.store->lock();
    auto rows = artifacts::forSession(g.db(), sid);
    ASSERT_EQ(rows.value().size(), 1u);
    EXPECT_EQ(rows.value()[0].status, ArtifactStatus::Missing);
}

TEST(MaintenanceTest, IntegrityCheckPassesOnHealthyStoreAndReportsDamage) {
    Env env;
    const auto gid = env.addGame("Healthy");
    const auto sid = env.addSession(gid, CaptureState::Completed);
    writeText(env.data / L"sessions" / L"committed" / fromUtf8(sid.toString()) / L"f.bin", "frames");
    ArtifactService arts(*env.store);
    ASSERT_TRUE(arts.registerFile(sid, "sessions/committed/" + sid.toString() + "/f.bin", ArtifactKind::FrameChunk, ArtifactRetention::Keep).ok());
    MaintenanceService maint(*env.store);
    auto ok = maint.checkIntegrity();
    ASSERT_TRUE(ok.ok());
    EXPECT_TRUE(ok.value().ok);
    EXPECT_EQ(ok.value().schemaVersion, latestSchemaVersion());

    // Damage: remove the artifact file, and create a dangling foreign key by bypassing enforcement.
    std::filesystem::remove(env.data / L"sessions" / L"committed" / fromUtf8(sid.toString()) / L"f.bin");
    {
        auto g = env.store->lock();
        ASSERT_TRUE(g.db().exec("PRAGMA foreign_keys=OFF;").ok());
        ASSERT_TRUE(g.db().exec("INSERT INTO findings(id, session_id, rule_id, rule_version, classification, severity, confidence, created_utc) "
                                "VALUES('f1','00000000-0000-4000-8000-000000000000','r','1','c','info','observed',1);").ok());
        ASSERT_TRUE(g.db().exec("PRAGMA foreign_keys=ON;").ok());
    }
    auto bad = maint.checkIntegrity();
    ASSERT_TRUE(bad.ok());
    EXPECT_FALSE(bad.value().ok);
    EXPECT_FALSE(bad.value().databaseIssues.empty());
    ASSERT_EQ(bad.value().artifactIssues.size(), 1u);
    EXPECT_EQ(bad.value().artifactIssues[0].problem, "missing");
}

TEST(LoggerTest, RotatesAndStaysBounded) {
    TempDir dir("log");
    ASSERT_TRUE(Logger::instance().open(dir.path(), 2000, 2).ok());
    for (int i = 0; i < 200; ++i) logInfo("test", "line number " + std::to_string(i) + " with some padding to grow the file");
    Logger::instance().close();
    int files = 0;
    std::int64_t total = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir.path())) {
        ++files;
        total += static_cast<std::int64_t>(e.file_size());
    }
    EXPECT_LE(files, 3);
    EXPECT_LE(total, 3 * 2400);
    EXPECT_GE(files, 2);
}

}  // namespace
}  // namespace ludoris::storage
