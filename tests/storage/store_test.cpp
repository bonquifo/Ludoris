#include "../../src/platform/qpc.h"
#include "../../src/platform/uuid_gen.h"
#include "../../src/storage/preferences.h"
#include "../../src/storage/repositories.h"
#include "../../src/storage/store.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

namespace ludoris::storage {
namespace {

using testing::TempDir;

std::unique_ptr<Store> openStore(const TempDir& dir, OpenMode mode = OpenMode::ReadWrite) {
    auto s = Store::open(dir.path(), mode);
    EXPECT_TRUE(s.ok()) << (s.ok() ? "" : s.error().technicalDetail + " / " + s.error().userMessage);
    return s.ok() ? std::move(s).value() : nullptr;
}

GameRow makeGame(const std::string& name, std::optional<std::int64_t> activity = std::nullopt) {
    GameRow r;
    r.profile.id = newId<GameTag>();
    r.profile.displayName = name;
    r.profile.availability = Availability::PathNotSaved;
    r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1'000'000);
    r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
    if (activity) r.lastActivityUtc = UtcMicros(*activity);
    return r;
}

SessionRow makeSession(const GameId& game, CaptureState state = CaptureState::Completed) {
    SessionRow s;
    s.id = newId<SessionTag>();
    s.gameId = game;
    s.state = state;
    s.startUtc = UtcMicros(5'000'000);
    s.createdUtc = s.updatedUtc = UtcMicros(5'000'000);
    return s;
}

TEST(StoreTest, FreshDatabaseHasEveryTableAndSafePragmas) {
    TempDir dir("fresh");
    auto store = openStore(dir);
    ASSERT_TRUE(store);
    EXPECT_EQ(store->schemaVersion(), latestSchemaVersion());
    auto g = store->lock();
    const char* tables[] = {"schema_migrations", "preferences", "games", "game_builds", "hardware_snapshots", "inspections",
                            "inspection_evidence", "sessions", "session_streams", "frame_rows", "frame_chunks", "sensor_rows", "sensor_chunks",
                            "events", "artifacts", "summaries", "evidence", "findings", "finding_evidence", "comparison_runs",
                            "estimates", "estimate_sources", "import_provenance", "operations"};
    for (const char* t : tables) {
        auto n = g.db().scalarInt(std::string("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='") + t + "';");
        ASSERT_TRUE(n.ok());
        EXPECT_EQ(n.value(), 1) << "missing table " << t;
    }
    EXPECT_EQ(g.db().scalarText("PRAGMA journal_mode;").value(), "wal");
    EXPECT_EQ(g.db().scalarInt("PRAGMA foreign_keys;").value(), 1);
    EXPECT_EQ(g.db().scalarInt("PRAGMA synchronous;").value(), 2);   // FULL
    EXPECT_EQ(g.db().scalarInt("PRAGMA busy_timeout;").value(), 5000);
}

TEST(StoreTest, ReopenKeepsData) {
    TempDir dir("reopen");
    GameRow row = makeGame("Reopen Me");
    {
        auto store = openStore(dir);
        ASSERT_TRUE(store);
        auto g = store->lock();
        ASSERT_TRUE(games::insert(g.db(), row).ok());
    }
    auto store = openStore(dir);
    ASSERT_TRUE(store);
    auto g = store->lock();
    auto got = games::get(g.db(), row.profile.id);
    ASSERT_TRUE(got.ok());
    EXPECT_EQ(got.value().profile.displayName, "Reopen Me");
    EXPECT_EQ(store->schemaVersion(), latestSchemaVersion());
}

// A v1 database (only migration 0001 applied, with data) upgrades to a later schema without data loss.
TEST(MigrationTest, UpgradesV1FixtureToLatest) {
    TempDir dir("migrate");
    auto root = DataRoot::open(dir.path());
    ASSERT_TRUE(root.ok());
    auto conn = Connection::open(root.value().dbFile());
    ASSERT_TRUE(conn.ok());
    Connection& db = *conn.value();

    std::vector<Migration> v1 = {builtInMigrations().front()};
    ASSERT_TRUE(migrate(db, v1).ok());
    // Written with SQL: the repository code describes the current schema, not the first one.
    const GameRow row = makeGame("Old Data");
    ASSERT_TRUE(db.exec("INSERT INTO games(id, display_name, path_identity, remember_path, availability_status, created_utc, "
                        "updated_utc) VALUES('" + row.profile.id.toString() + "','Old Data','" + row.pathIdentity +
                        "',0,'path_not_saved',1,1);").ok());

    std::vector<Migration> v2 = v1;
    v2.push_back(Migration{2, "test_add_note", "ALTER TABLE games ADD COLUMN note TEXT; CREATE INDEX ix_games_note ON games(note);"});
    auto report = migrate(db, v2);
    ASSERT_TRUE(report.ok()) << report.error().technicalDetail;
    EXPECT_EQ(report.value().fromVersion, 1);
    EXPECT_EQ(report.value().toVersion, 2);
    EXPECT_EQ(currentSchemaVersion(db).value(), 2);
    EXPECT_EQ(db.scalarText("SELECT display_name FROM games;").value(), "Old Data");
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM pragma_table_info('games') WHERE name='note';").value(), 1);
    // Running again is a no-op.
    EXPECT_TRUE(migrate(db, v2).value().applied.empty());
}

TEST(MigrationTest, FailingMigrationRollsBackCompletely) {
    TempDir dir("rollback");
    auto root = DataRoot::open(dir.path());
    auto conn = Connection::open(root.value().dbFile());
    Connection& db = *conn.value();
    std::vector<Migration> list = {builtInMigrations().front()};
    ASSERT_TRUE(migrate(db, list).ok());
    list.push_back(Migration{2, "test_bad",
                             "CREATE TABLE half_done(x INTEGER); INSERT INTO half_done VALUES(1); INSERT INTO no_such_table VALUES(1);"});
    auto bad = migrate(db, list);
    ASSERT_FALSE(bad.ok());
    EXPECT_EQ(bad.error().code, ErrorCode::MigrationFailed);
    EXPECT_EQ(currentSchemaVersion(db).value(), 1);
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM sqlite_master WHERE name='half_done';").value(), 0) << "partial DDL must be rolled back";
    EXPECT_FALSE(db.inTransaction());
    // A corrected migration then applies.
    list.back() = Migration{2, "test_fixed", "CREATE TABLE half_done(x INTEGER);"};
    EXPECT_TRUE(migrate(db, list).ok());
    EXPECT_EQ(currentSchemaVersion(db).value(), 2);
}

TEST(MigrationTest, RefusesSchemaNewerThanApp) {
    TempDir dir("newer");
    {
        auto root = DataRoot::open(dir.path());
        auto conn = Connection::open(root.value().dbFile());
        std::vector<Migration> list = builtInMigrations();
        list.push_back(Migration{latestSchemaVersion() + 1, "future", "CREATE TABLE future_thing(x);"});
        ASSERT_TRUE(migrate(*conn.value(), list).ok());
    }
    auto store = Store::open(dir.path());
    ASSERT_FALSE(store.ok());
    EXPECT_EQ(store.error().code, ErrorCode::SchemaNewerThanApp);
    // Nothing was modified.
    auto root = DataRoot::open(dir.path(), false);
    auto conn = Connection::open(root.value().dbFile(), OpenOptions{false, true});
    EXPECT_EQ(currentSchemaVersion(*conn.value()).value(), latestSchemaVersion() + 1);
}

// The real upgrade from the first schema keeps working and the estimate roles of schema 2 are accepted afterwards.
TEST(MigrationTest, UpgradesTheFirstSchemaToTheCurrentOne) {
    TempDir dir("v1-current");
    auto root = DataRoot::open(dir.path());
    auto conn = Connection::open(root.value().dbFile());
    Connection& db = *conn.value();
    ASSERT_TRUE(migrate(db, {builtInMigrations().front()}).ok());
    auto report = migrate(db, builtInMigrations());
    ASSERT_TRUE(report.ok()) << report.error().technicalDetail;
    EXPECT_EQ(report.value().toVersion, latestSchemaVersion());
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM pragma_table_info('estimate_sources');").value(), 3);
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM sqlite_master WHERE name='estimate_sources' AND sql LIKE '%holdout_b%';").value(), 1);
}

// Recordings made before "Ultra Quality" DLSS had a mode get it from the settings they stored.
TEST(MigrationTest, FillsInUltraQualityDlssFromTheStoredSettings) {
    TempDir dir("ultra");
    auto root = DataRoot::open(dir.path());
    auto conn = Connection::open(root.value().dbFile());
    Connection& db = *conn.value();
    const std::vector<Migration> all = builtInMigrations();
    ASSERT_TRUE(migrate(db, {all.begin(), all.begin() + 6}).ok());
    const GameRow row = makeGame("Settings Kept");
    ASSERT_TRUE(games::insert(db, row).ok());

    const auto recording = [&](const std::string& source, const std::string& upscaler, const std::string& quality) {
        SessionRow s = makeSession(row.profile.id);
        TestConditions c;
        if (source == "manual") c.upscaler = {UpscalerMode::Native, ValueSource::Manual};
        s.conditions = c;
        EXPECT_TRUE(sessions::insert(db, s).ok());
        const nlohmann::json items = {{{"key", "upscale"}, {"meaning", "upscaler"}, {"value", upscaler}},
                                      {{"key", "upscale_quality"}, {"meaning", "upscaler_quality"}, {"value", quality}}};
        EXPECT_TRUE(facts::append(db, s.id, "settings_game", {{"items", items}}).ok());
        return s.id.toString();
    };
    const auto ultra = recording("unknown", "DLSS", "UltraQuality");
    const auto other = recording("unknown", "DLSS", "UltraPerformance");
    const auto fsr = recording("unknown", "FSR", "UltraQuality");
    const auto typed = recording("manual", "DLSS", "UltraQuality");

    ASSERT_TRUE(migrate(db, all).ok());
    const auto upscalerOf = [&](const std::string& id) {
        return db.scalarText("SELECT json_extract(conditions_json, '$.upscaler.value') FROM sessions WHERE id = '" + id + "';").value();
    };
    EXPECT_EQ(upscalerOf(ultra), "dlss_ultra_quality");
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM sessions WHERE json_extract(conditions_json, '$.upscaler.value') IS NULL;").value(), 2)
        << other << " " << fsr;
    EXPECT_EQ(upscalerOf(typed), "native") << "what the player entered is not replaced";
}

TEST(MigrationTest, DetectsTamperedHistory) {
    TempDir dir("tamper");
    {
        auto store = openStore(dir);
        auto g = store->lock();
        ASSERT_TRUE(g.db().exec("UPDATE schema_migrations SET checksum = '" + std::string(64, 'a') + "' WHERE version = 1;").ok());
    }
    auto store = Store::open(dir.path());
    ASSERT_FALSE(store.ok());
    EXPECT_EQ(store.error().code, ErrorCode::IntegrityError);
}

TEST(MigrationTest, ChecksumsAreStableAndRecorded) {
    TempDir dir("checksum");
    auto store = openStore(dir);
    auto g = store->lock();
    auto stored = g.db().scalarText("SELECT checksum FROM schema_migrations WHERE version = 1;");
    ASSERT_TRUE(stored.ok());
    EXPECT_EQ(stored.value(), migrationChecksum(builtInMigrations().front()));
    EXPECT_EQ(stored.value().size(), 64u);
}

TEST(SchemaTest, ForeignKeysAreEnforced) {
    TempDir dir("fk");
    auto store = openStore(dir);
    auto g = store->lock();
    // A session for a game that does not exist is rejected.
    SessionRow orphan = makeSession(newId<GameTag>());
    auto bad = sessions::insert(g.db(), orphan);
    ASSERT_FALSE(bad.ok());
    EXPECT_EQ(bad.error().code, ErrorCode::ValidationFailed);

    // Deleting a game that still has sessions is restricted.
    GameRow game = makeGame("FK Game");
    ASSERT_TRUE(games::insert(g.db(), game).ok());
    ASSERT_TRUE(sessions::insert(g.db(), makeSession(game.profile.id)).ok());
    auto del = games::remove(g.db(), game.profile.id);
    ASSERT_FALSE(del.ok());
    EXPECT_EQ(del.error().code, ErrorCode::ValidationFailed);
}

TEST(SchemaTest, UniqueGameIdentityAmongActiveProfiles) {
    TempDir dir("unique");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow a = makeGame("A");
    GameRow b = makeGame("B");
    b.pathIdentity = a.pathIdentity;
    ASSERT_TRUE(games::insert(g.db(), a).ok());
    auto dup = games::insert(g.db(), b);
    ASSERT_FALSE(dup.ok());
    EXPECT_EQ(dup.error().code, ErrorCode::AlreadyExists);
    // An archived profile does not block re-adding the same program.
    ASSERT_TRUE(games::archive(g.db(), a.profile.id, UtcMicros(2'000'000)).ok());
    EXPECT_TRUE(games::insert(g.db(), b).ok());
}

TEST(SchemaTest, EnumAndJsonConstraintsReject) {
    TempDir dir("checks");
    auto store = openStore(dir);
    auto g = store->lock();
    EXPECT_FALSE(g.db().exec("INSERT INTO preferences VALUES('k','not json',1);").ok());
    GameRow game = makeGame("Checks");
    ASSERT_TRUE(games::insert(g.db(), game).ok());
    SessionRow s = makeSession(game.profile.id);
    ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    EXPECT_FALSE(g.db().exec("UPDATE sessions SET state = 'bogus' WHERE sid = 1;").ok());
    EXPECT_FALSE(g.db().exec("UPDATE games SET availability_status = 'weird';").ok());
}

TEST(SchemaTest, SensorSampleValueNullExactlyWhenStatusNotOk) {
    TempDir dir("sensor");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow game = makeGame("Sensors");
    ASSERT_TRUE(games::insert(g.db(), game).ok());
    ASSERT_TRUE(sessions::insert(g.db(), makeSession(game.profile.id)).ok());
    ASSERT_TRUE(g.db().exec("INSERT INTO sensor_channels VALUES(1,1,'device','gpu0','gpu.temperature','celsius','nvml');").ok());
    EXPECT_TRUE(g.db().exec("INSERT INTO sensor_rows VALUES(1,1,0,0,1000000000,61.0,'ok',NULL);").ok());
    EXPECT_TRUE(g.db().exec("INSERT INTO sensor_rows VALUES(1,1,1,1000000000,2000000000,NULL,'unsupported','no sensor');").ok());
    EXPECT_FALSE(g.db().exec("INSERT INTO sensor_rows VALUES(1,1,2,2000000000,3000000000,NULL,'ok',NULL);").ok()) << "ok needs a value";
    EXPECT_FALSE(g.db().exec("INSERT INTO sensor_rows VALUES(1,1,3,3000000000,4000000000,0.0,'lost',NULL);").ok()) << "missing must not be 0";
}

TEST(SchemaTest, SixtyFourBitValuesRoundTrip) {
    TempDir dir("int64");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow game = makeGame("Big Numbers");
    ASSERT_TRUE(games::insert(g.db(), game).ok());
    SessionRow s = makeSession(game.profile.id);
    s.framesReceived = 6'000'000'000LL;                       // > 2^32
    s.activeDurationNs = 9'000'000'000'000'000'000LL;         // near INT64_MAX
    s.targetCreationFiletime = 133'900'000'000'000'000LL;
    ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    auto back = sessions::get(g.db(), s.id);
    ASSERT_TRUE(back.ok());
    EXPECT_EQ(*back.value().framesReceived, 6'000'000'000LL);
    EXPECT_EQ(*back.value().activeDurationNs, 9'000'000'000'000'000'000LL);
    EXPECT_EQ(*back.value().targetCreationFiletime, 133'900'000'000'000'000LL);

    ASSERT_TRUE(g.db().exec("INSERT INTO session_streams(id, session_id, process_json, swapchain_key, domain) "
                            "SELECT 'stream-1', id, '{}', 'sc', 'app_frame' FROM sessions;").ok());
    ASSERT_TRUE(g.db().exec("INSERT INTO frame_rows(session_sid, stream_sid, seq, elapsed_ns, qpc_ticks, duration_ms, frame_type, display_result) "
                            "VALUES(1,1,0,8000000000000000000, 9000000000000000001, 16.6,'application','displayed');").ok());
    EXPECT_EQ(g.db().scalarInt("SELECT qpc_ticks FROM frame_intervals;").value(), 9'000'000'000'000'000'001LL);
    // Missing CPU/GPU timings are NULL, not zero.
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM frame_intervals WHERE cpu_busy_ms IS NULL AND gpu_busy_ms IS NULL;").value(), 1);

    ArtifactRow art;
    art.id = newId<ArtifactTag>();
    art.sessionId = s.id;
    art.relpath = "sessions/committed/x/big.bin";
    art.byteSize = 12LL * 1024 * 1024 * 1024;
    art.sha256 = std::string(64, 'b');
    art.createdUtc = UtcMicros(1);
    ASSERT_TRUE(artifacts::insert(g.db(), art).ok());
    EXPECT_EQ(artifacts::forSession(g.db(), s.id).value().front().byteSize, 12LL * 1024 * 1024 * 1024);
}

TEST(SchemaTest, UnicodeTextRoundTrips) {
    TempDir dir("unicode");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow row = makeGame("ゲーム 游戏 🎮 Ünïcödé \"quoted\" 'single' % _");
    row.profile.rememberPath = true;
    row.profile.selectedPath = "D:\\Games\\ゲーム フォルダ\\🎮 Edition\\game 日本語.exe";
    row.profile.availability = Availability::Available;
    ASSERT_TRUE(games::insert(g.db(), row).ok());
    auto back = games::get(g.db(), row.profile.id);
    ASSERT_TRUE(back.ok());
    EXPECT_EQ(back.value().profile.displayName, row.profile.displayName);
    EXPECT_EQ(back.value().profile.selectedPath, row.profile.selectedPath);
}

TEST(SchemaTest, VeryLongPathsRoundTrip) {
    TempDir dir("longpath");
    auto store = openStore(dir);
    auto g = store->lock();
    std::string longPath = "D:\\Games";
    for (int i = 0; i < 40; ++i) longPath += "\\segment_number_" + std::to_string(i);
    longPath += "\\game.exe";
    ASSERT_GT(longPath.size(), 600u);
    GameRow row = makeGame("Long Path");
    row.profile.rememberPath = true;
    row.profile.selectedPath = longPath;
    row.profile.availability = Availability::Available;
    ASSERT_TRUE(games::insert(g.db(), row).ok());
    EXPECT_EQ(games::get(g.db(), row.profile.id).value().profile.selectedPath, longPath);
}

TEST(StoreTest, ReadOnlyDatabaseFileIsReportedAsDenied) {
    TempDir dir("readonly");
    std::filesystem::path dbFile;
    {
        auto store = openStore(dir);
        ASSERT_TRUE(store);
        dbFile = store->root().dbFile();
    }
    ASSERT_TRUE(SetFileAttributesW(dbFile.c_str(), FILE_ATTRIBUTE_READONLY));
    struct Restore {
        std::filesystem::path p;
        ~Restore() { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); }
    } restore{dbFile};

    auto rw = Store::open(dir.path(), OpenMode::ReadWrite);
    ASSERT_FALSE(rw.ok());
    EXPECT_EQ(rw.error().code, ErrorCode::Denied);

    auto ro = Store::open(dir.path(), OpenMode::ReadOnlyExisting);
    ASSERT_TRUE(ro.ok()) << ro.error().technicalDetail;
    EXPECT_TRUE(ro.value()->readOnly());
    auto g = ro.value()->lock();
    auto write = games::insert(g.db(), makeGame("Cannot Write"));
    ASSERT_FALSE(write.ok());
    EXPECT_EQ(write.error().code, ErrorCode::Denied);
    EXPECT_TRUE(games::all(g.db()).ok());   // reading still works
}

TEST(StoreTest, DiskFullIsReportedAndDatabaseStaysConsistent) {
    TempDir dir("diskfull");
    auto store = openStore(dir);
    auto g = store->lock();
    const std::int64_t pages = g.db().scalarInt("PRAGMA page_count;").value();
    ASSERT_TRUE(g.db().exec("PRAGMA max_page_count = " + std::to_string(pages + 40) + ";").ok());
    std::optional<Error> failure;
    for (int i = 0; i < 2000 && !failure; ++i) {
        GameRow row = makeGame(std::string(200, 'x') + std::to_string(i));
        auto r = games::insert(g.db(), row);
        if (!r.ok()) failure = r.error();
    }
    ASSERT_TRUE(failure.has_value()) << "the page limit should have been hit";
    EXPECT_EQ(failure->code, ErrorCode::DiskFull);
    EXPECT_FALSE(g.db().inTransaction());
    EXPECT_EQ(g.db().scalarText("PRAGMA integrity_check;").value(), "ok");
    ASSERT_TRUE(g.db().exec("PRAGMA max_page_count = 1073741823;").ok());
    EXPECT_TRUE(games::insert(g.db(), makeGame("After Space Returns")).ok());
}

TEST(StatementTest, TransactionRollsBackUnlessCommitted) {
    TempDir dir("tx");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow kept = makeGame("Kept");
    GameRow lost = makeGame("Lost");
    {
        auto tx = Transaction::begin(g.db());
        ASSERT_TRUE(tx.ok());
        ASSERT_TRUE(games::insert(g.db(), kept).ok());
        ASSERT_TRUE(tx.value().commit().ok());
    }
    {
        auto tx = Transaction::begin(g.db());
        ASSERT_TRUE(tx.ok());
        ASSERT_TRUE(games::insert(g.db(), lost).ok());
    }   // destructor rolls back
    EXPECT_TRUE(games::get(g.db(), kept.profile.id).ok());
    EXPECT_EQ(games::get(g.db(), lost.profile.id).error().code, ErrorCode::NotFound);
}

TEST(StatementTest, SqlInjectionStringsAreBoundAsData) {
    TempDir dir("inject");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow row = makeGame("x'); DROP TABLE games; --");
    ASSERT_TRUE(games::insert(g.db(), row).ok());
    EXPECT_EQ(games::get(g.db(), row.profile.id).value().profile.displayName, "x'); DROP TABLE games; --");
    GameListQuery q;
    q.search = "'; DROP TABLE games; --";
    EXPECT_TRUE(games::list(g.db(), q).ok());
    EXPECT_EQ(g.db().scalarInt("SELECT COUNT(*) FROM games;").value(), 1);
}

TEST(RepositoryTest, KeysetPaginationCoversEveryRowOnceInOrder) {
    TempDir dir("paging");
    auto store = openStore(dir);
    auto g = store->lock();
    std::vector<std::string> names = {"delta", "Alpha", "charlie", "Bravo", "echo", "Foxtrot", "golf"};
    std::int64_t activity = 100;
    for (const auto& n : names) ASSERT_TRUE(games::insert(g.db(), makeGame(n, activity += 10)).ok());

    for (GameSort sort : {GameSort::Name, GameSort::RecentActivity, GameSort::LastCapture, GameSort::AvgFps, GameSort::OnePctLow}) {
        GameListQuery q;
        q.sort = sort;
        q.pageSize = 3;
        std::vector<std::string> seen;
        int pages = 0;
        for (;;) {
            auto page = games::list(g.db(), q);
            ASSERT_TRUE(page.ok()) << page.error().technicalDetail;
            ++pages;
            for (const auto& it : page.value().items) seen.push_back(it.profile.displayName);
            if (!page.value().nextCursor) break;
            q.cursor = page.value().nextCursor;
            ASSERT_LT(pages, 10);
        }
        EXPECT_EQ(pages, 3);
        std::vector<std::string> sorted = seen;
        std::sort(sorted.begin(), sorted.end());
        std::vector<std::string> expected = names;
        std::sort(expected.begin(), expected.end());
        EXPECT_EQ(sorted, expected) << "every game exactly once for sort " << toString(sort);
        if (sort == GameSort::Name) {
            EXPECT_EQ(seen, (std::vector<std::string>{"Alpha", "Bravo", "charlie", "delta", "echo", "Foxtrot", "golf"}));
        }
        if (sort == GameSort::RecentActivity) EXPECT_EQ(seen.front(), "golf");
    }
}

TEST(RepositoryTest, SearchTreatsWildcardsLiterally) {
    TempDir dir("search");
    auto store = openStore(dir);
    auto g = store->lock();
    ASSERT_TRUE(games::insert(g.db(), makeGame("100% Orange Juice")).ok());
    ASSERT_TRUE(games::insert(g.db(), makeGame("Totally Normal")).ok());
    GameListQuery q;
    q.search = "%";
    EXPECT_EQ(games::list(g.db(), q).value().items.size(), 1u);
    q.search = "juice";
    EXPECT_EQ(games::list(g.db(), q).value().items.size(), 1u);
    q.search = "";
    EXPECT_EQ(games::list(g.db(), q).value().items.size(), 2u);
    q.cursor = "garbage";
    EXPECT_EQ(games::list(g.db(), q).error().code, ErrorCode::InvalidArgument);
}

TEST(RepositoryTest, ListFiltersAndMetricsComeFromSummariesNeverZero) {
    TempDir dir("filters");
    auto store = openStore(dir);
    auto g = store->lock();
    GameRow withReport = makeGame("With Report");
    GameRow added = makeGame("Only Added");
    GameRow missing = makeGame("Missing One");
    missing.profile.availability = Availability::Missing;
    for (const auto* r : {&withReport, &added, &missing}) ASSERT_TRUE(games::insert(g.db(), *r).ok());
    SessionRow s = makeSession(withReport.profile.id);
    ASSERT_TRUE(sessions::insert(g.db(), s).ok());
    ASSERT_TRUE(g.db().exec("INSERT INTO summaries(id, session_id, domain, selector, algorithm_version, eligible_count, excluded_count, "
                            "coverage_json, metrics_json, created_utc) VALUES('sum1','" + s.id.toString() +
                            "','app_frame','session','1',100,0,'{}','{\"avgFps\":144.5,\"onePercentLowFps\":97.25}',1);").ok());

    auto list = [&](GameFilter f) {
        GameListQuery q;
        q.filter = f;
        return games::list(g.db(), q).value().items;
    };
    auto reports = list(GameFilter::WithReports);
    ASSERT_EQ(reports.size(), 1u);
    EXPECT_EQ(reports[0].profile.displayName, "With Report");
    ASSERT_TRUE(reports[0].avgFps.has_value());
    EXPECT_DOUBLE_EQ(*reports[0].avgFps, 144.5);
    EXPECT_DOUBLE_EQ(*reports[0].onePctLowFps, 97.25);
    EXPECT_EQ(reports[0].reportCount, 1);
    EXPECT_EQ(list(GameFilter::Missing).size(), 1u);
    EXPECT_EQ(list(GameFilter::AddedOnly).size(), 2u);
    for (const auto& it : list(GameFilter::AddedOnly)) {
        EXPECT_FALSE(it.avgFps.has_value()) << "no capture means no value, never 0";
        EXPECT_FALSE(it.lastCaptureUtc.has_value());
    }
}

TEST(SnapshotTest, ImmutableAndRoundTrips) {
    TempDir dir("snap");
    auto store = openStore(dir);
    auto g = store->lock();
    HardwareSnapshot snap;
    snap.id = newId<SnapshotTag>();
    snap.collectedUtc = UtcMicros(1'700'000'000'000'000LL);
    snap.osBuild = "10.0.26300.1";
    snap.driverVersions["nvidia"] = "621.47";
    snap.capabilityStatuses["nvml.loaded"] = MetricStatus::Ok;
    snap.capabilityStatuses["etw.detailed_kernel"] = MetricStatus::Denied;
    snap.freshnessNote = "collected now";
    ASSERT_TRUE(snapshots::insert(g.db(), snap).ok());

    auto back = snapshots::get(g.db(), snap.id);
    ASSERT_TRUE(back.ok()) << back.error().technicalDetail;
    EXPECT_EQ(nlohmann::json(back.value()), nlohmann::json(snap));

    auto update = g.db().exec("UPDATE hardware_snapshots SET os_build = 'tampered';");
    ASSERT_FALSE(update.ok());
    EXPECT_NE(update.error().technicalDetail.find("immutable"), std::string::npos);
    EXPECT_EQ(snapshots::get(g.db(), snap.id).value().osBuild, "10.0.26300.1");

    auto page = snapshots::list(g.db(), 10, std::nullopt);
    ASSERT_TRUE(page.ok());
    EXPECT_EQ(page.value().items.size(), 1u);
}

TEST(SnapshotTest, ASnapshotFromBeforeTheMainboardWasReadSaysSo) {
    TempDir dir("snapold");
    auto store = openStore(dir);
    auto g = store->lock();
    ASSERT_TRUE(g.db().exec("INSERT INTO hardware_snapshots(id, captured_utc, os_build, cpu_json, ram_json, storage_json, "
                            "display_json, gpu_list_json, driver_versions_json, sources_json, capabilities_json) VALUES("
                            "'01890000-0000-7000-8000-000000000001', 5, '10.0', '{}', '{}', '[]', '[{}]', '[{}]', '{}', '{}', '{}');"));
    const auto back = snapshots::get(g.db(), *SnapshotId::parse("01890000-0000-7000-8000-000000000001"));
    ASSERT_TRUE(back.ok()) << back.error().technicalDetail;
    const std::string why = "recorded before Ludoris read this";
    EXPECT_EQ(back.value().platform.boardProduct.reason, why);
    EXPECT_EQ(back.value().platform.boardProduct.status, MetricStatus::NotCollected);
    ASSERT_EQ(back.value().gpus.size(), 1u);
    EXPECT_EQ(back.value().gpus[0].fanCount.reason, why);
    ASSERT_EQ(back.value().displays.size(), 1u);
    EXPECT_EQ(back.value().displays[0].connection.reason, why);
}

TEST(SnapshotTest, UnavailableByteCountsAreStoredAsNullNotZero) {
    TempDir dir("snapnull");
    auto store = openStore(dir);
    auto g = store->lock();
    HardwareSnapshot snap;
    snap.id = newId<SnapshotTag>();
    snap.collectedUtc = UtcMicros(5);
    snap.memory.countersStatus = MetricStatus::NotCollected;
    StorageInfo okVol;
    okVol.volume = "C:";
    okVol.volumeSpaceStatus = MetricStatus::Ok;
    okVol.volumeTotalBytes = ByteCount(1000);
    okVol.volumeFreeBytes = ByteCount(400);
    StorageInfo badVol;
    badVol.volume = "D:";
    badVol.volumeSpaceStatus = MetricStatus::Denied;
    snap.storage = {okVol, badVol};
    ASSERT_TRUE(snapshots::insert(g.db(), snap).ok());

    auto raw = g.db().scalarText("SELECT ram_json FROM hardware_snapshots;");
    ASSERT_TRUE(raw.ok());
    EXPECT_TRUE(nlohmann::json::parse(raw.value())["totalPhysical"].is_null());
    auto rawStorage = nlohmann::json::parse(g.db().scalarText("SELECT storage_json FROM hardware_snapshots;").value());
    EXPECT_EQ(rawStorage[0]["volumeTotalBytes"], 1000);
    EXPECT_TRUE(rawStorage[1]["volumeTotalBytes"].is_null());
    EXPECT_TRUE(rawStorage[1]["volumeFreeBytes"].is_null());

    auto back = snapshots::get(g.db(), snap.id);
    ASSERT_TRUE(back.ok()) << back.error().technicalDetail;
    EXPECT_EQ(back.value().storage[1].volumeSpaceStatus, MetricStatus::Denied);
    EXPECT_EQ(back.value().storage[0].volumeTotalBytes.value, 1000);
}

TEST(PreferenceTest, DefaultsValidationAndPersistence) {
    TempDir dir("prefs");
    {
        auto store = openStore(dir);
        PreferenceService prefs(*store);
        auto all = prefs.list();
        ASSERT_TRUE(all.ok());
        EXPECT_EQ(all.value().size(), preferenceDefinitions().size());
        for (const auto& e : all.value()) EXPECT_TRUE(e.isDefault) << e.key;
        EXPECT_EQ(prefs.get("capture.record_limit_s").value().value, 0);
        EXPECT_EQ(prefs.get("capture.spool_max_bytes").value().value, 2048LL * 1024 * 1024);
        EXPECT_TRUE(prefs.get("hardware.selected_adapter").value().value.is_null());

        EXPECT_TRUE(prefs.set("layout.view", "list").ok());
        EXPECT_TRUE(prefs.set("layout.sort", "name").ok());
        EXPECT_TRUE(prefs.set("layout.filter", "with_reports").ok());
        EXPECT_TRUE(prefs.set("layout.search", "検索 🔍").ok());
        EXPECT_TRUE(prefs.setFromText("capture.sample_interval_ms", "500").ok());
        EXPECT_TRUE(prefs.setFromText("privacy.include_paths_in_exports", "true").ok());
        EXPECT_TRUE(prefs.setFromText("hardware.selected_adapter", "pci:0000:01:00.0").ok());

        // Rejections: unknown key, wrong type, below/above range, bad enum, control characters, empty nullable.
        EXPECT_EQ(prefs.set("nope.key", 1).error().code, ErrorCode::InvalidArgument);
        EXPECT_EQ(prefs.set("capture.record_limit_s", "long").error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("capture.record_limit_s", 59).error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("capture.record_limit_s", 7201).error().code, ErrorCode::ValidationFailed);
        EXPECT_TRUE(prefs.set("capture.record_limit_s", 60).ok());
        EXPECT_TRUE(prefs.set("capture.record_limit_s", 0).ok()) << "no limit";
        EXPECT_TRUE(prefs.set("capture.record_limit_s", 7200).ok());
        EXPECT_EQ(prefs.set("capture.sample_interval_ms", 249).error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("capture.spool_max_bytes", 1024).error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("layout.view", "tiles").error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("layout.search", std::string("a\x01" "b")).error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("deep.ghidra_path", "").error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.setFromText("capture.arm_timeout_s", "12x").error().code, ErrorCode::ValidationFailed);
        EXPECT_EQ(prefs.set("privacy.save_summaries", 1).error().code, ErrorCode::ValidationFailed);
    }
    {   // reopen: layout persists
        auto store = openStore(dir);
        PreferenceService prefs(*store);
        EXPECT_EQ(prefs.get("layout.view").value().value, "list");
        EXPECT_EQ(prefs.get("layout.sort").value().value, "name");
        EXPECT_EQ(prefs.get("layout.filter").value().value, "with_reports");
        EXPECT_EQ(prefs.get("layout.search").value().value, "検索 🔍");
        EXPECT_EQ(prefs.get("capture.sample_interval_ms").value().value, 500);
        EXPECT_EQ(prefs.get("capture.record_limit_s").value().value, 7200);
        EXPECT_EQ(prefs.get("privacy.include_paths_in_exports").value().value, true);
        EXPECT_FALSE(prefs.get("layout.view").value().isDefault);
        ASSERT_TRUE(prefs.reset("layout.view").ok());
        EXPECT_EQ(prefs.get("layout.view").value().value, "grid");
        EXPECT_TRUE(prefs.setFromText("hardware.selected_adapter", "none").ok());
        EXPECT_TRUE(prefs.get("hardware.selected_adapter").value().value.is_null());
    }
}

TEST(OperationsTest, RecordsOutcomeAndStructuredError) {
    TempDir dir("ops");
    auto store = openStore(dir);
    auto g = store->lock();
    auto op = operations::begin(g.db(), "test", UtcMicros(10));
    ASSERT_TRUE(op.ok());
    ASSERT_TRUE(operations::finish(g.db(), op.value(), false, makeError(ErrorCode::DiskFull, Subsystem::Storage, "full"),
                                   nlohmann::json{{"k", 1}}, UtcMicros(20)).ok());
    EXPECT_EQ(g.db().scalarText("SELECT status FROM operations;").value(), "failed");
    auto err = nlohmann::json::parse(g.db().scalarText("SELECT error_json FROM operations;").value());
    EXPECT_EQ(err["code"], "disk_full");
}

TEST(ErrorMappingTest, SqliteCodesMapToStableErrorCodes) {
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_FULL, "t").code, ErrorCode::DiskFull);
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_BUSY, "t").code, ErrorCode::StoreBusy);
    EXPECT_TRUE(mapSqliteError(nullptr, SQLITE_BUSY, "t").retryable);
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_READONLY, "t").code, ErrorCode::Denied);
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_CORRUPT, "t").code, ErrorCode::IntegrityError);
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_CONSTRAINT_UNIQUE, "t").code, ErrorCode::AlreadyExists);
    EXPECT_EQ(mapSqliteError(nullptr, SQLITE_CONSTRAINT_FOREIGNKEY, "t").code, ErrorCode::ValidationFailed);
}

}  // namespace
// Schema 5 backfill: names that came from the path are "folder", names the player typed are kept as theirs.
TEST(MigrationTest, BackfillsWhereAGameNameCameFrom) {
    TempDir dir("v4-v5");
    auto root = DataRoot::open(dir.path());
    auto conn = Connection::open(root.value().dbFile());
    Connection& db = *conn.value();
    std::vector<Migration> upTo4(builtInMigrations().begin(), builtInMigrations().begin() + 4);
    ASSERT_TRUE(migrate(db, upTo4).ok());
    const auto insert = [&](const char* id, const char* name, const char* path, const char* art) {
        const std::string sql = std::string("INSERT INTO games(id, display_name, selected_path, path_identity, remember_path, artwork_relpath, "
                                            "availability_status, created_utc, updated_utc) VALUES('") +
                                id + "','" + name + "'," + (path ? "'" + std::string(path) + "'" : std::string("NULL")) + ",'" +
                                std::string(64, id[35]) + "'," + (path ? "1" : "0") + "," +
                                (art ? "'" + std::string(art) + "'" : std::string("NULL")) + ",'" +
                                (path ? "available" : "path_not_saved") + "',1,1);";
        ASSERT_TRUE(db.exec(sql).ok()) << sql;
    };
    insert("00000000-0000-0000-0000-000000000001", "Stem", "C:\\Games\\x\\stem.exe", nullptr);
    insert("00000000-0000-0000-0000-000000000002", "Folder Name", "C:\\Games\\folder name\\bin\\a.exe", nullptr);
    insert("00000000-0000-0000-0000-000000000003", "Typed By Me", "C:\\Games\\x\\b.exe", "artwork/x.png");
    insert("00000000-0000-0000-0000-000000000004", "No Path", nullptr, nullptr);
    ASSERT_TRUE(migrate(db, builtInMigrations()).ok());
    const auto source = [&](char last) {
        return db.scalarText(std::string("SELECT title_source FROM games WHERE id LIKE '%") + last + "';").value();
    };
    EXPECT_EQ(source('1'), "folder");
    EXPECT_EQ(source('2'), "folder");
    EXPECT_EQ(source('3'), "player");
    EXPECT_EQ(source('4'), "player");
    EXPECT_EQ(db.scalarText("SELECT artwork_source FROM games WHERE id LIKE '%3';").value(), "player");
    EXPECT_EQ(db.scalarInt("SELECT COUNT(*) FROM pragma_table_info('sessions') WHERE name='excluded_from_analysis';").value(), 1);
}

}  // namespace ludoris::storage
