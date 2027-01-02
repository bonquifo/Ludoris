#include "repositories.h"

#include "../platform/uuid_gen.h"

#include <algorithm>
#include <cstdio>

namespace ludoris::storage {

namespace {

Error notFound(const char* what, const std::string& id) {
    return makeError(ErrorCode::NotFound, Subsystem::Storage, std::string("The ") + what + " was not found.", id);
}

std::string str(std::string_view v) { return std::string(v); }

template <class E>
E enumOr(const std::string& s, E fallback) {
    return parseEnum<E>(s).value_or(fallback);
}

Result<std::string> checkedJson(const nlohmann::json& j) {
    try {
        return j.dump();
    } catch (const std::exception& e) {
        return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "A value could not be stored as JSON.", e.what());
    }
}

Result<nlohmann::json> parseJsonColumn(const std::string& text, const char* column) {
    auto j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded())
        return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "A stored record contains invalid data.",
                         std::string("column ") + column);
    return j;
}

constexpr const char* kGameColumns =
    "id, display_name, selected_path, selected_file_id, path_identity, remember_path, artwork_relpath, availability_status, "
    "last_activity_utc, created_utc, updated_utc, title_source, launcher, launcher_app_id, launcher_source, artwork_source, "
    "artwork_stamp, readout_in_careful";

// The identity columns, in the order kGameColumns lists them, starting at `first`.
void readIdentity(const Statement& st, int first, GameProfile& p) {
    p.titleSource = enumOr(st.text(first), TitleSource::Folder);
    p.launcher = st.optText(first + 1);
    p.launcherAppId = st.optText(first + 2);
    p.launcherSource = st.optText(first + 3);
    p.artworkSource = st.optText(first + 4);
    p.artworkStamp = st.optText(first + 5);
    p.readoutInCareful = st.i64(first + 6) != 0;
}

GameRow readGameRow(const Statement& st) {
    GameRow r;
    r.profile.id = *GameId::parse(st.text(0));
    r.profile.displayName = st.text(1);
    r.profile.selectedPath = st.optText(2);
    r.profile.selectedFileId = st.optText(3);
    r.pathIdentity = st.text(4);
    r.profile.rememberPath = st.i64(5) != 0;
    r.profile.artworkRelpath = st.optText(6);
    r.profile.availability = enumOr(st.text(7), Availability::Available);
    if (auto a = st.optI64(8)) r.lastActivityUtc = UtcMicros(*a);
    r.profile.createdUtc = UtcMicros(st.i64(9));
    r.profile.updatedUtc = UtcMicros(st.i64(10));
    readIdentity(st, 11, r.profile);
    return r;
}

}  // namespace

// ================= games =================
namespace games {

Status insert(Connection& db, const GameRow& row) {
    LUDORIS_TRY(st, db.prepare(std::string("INSERT INTO games(") + kGameColumns + ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);"));
    auto& s = st.value();
    s.bind(1, row.profile.id.toString())
        .bind(2, row.profile.displayName)
        .bind(3, row.profile.selectedPath)
        .bind(4, row.profile.selectedFileId)
        .bind(5, row.pathIdentity)
        .bind(6, row.profile.rememberPath)
        .bind(7, row.profile.artworkRelpath)
        .bind(8, str(toString(row.profile.availability)));
    if (row.lastActivityUtc) s.bind(9, row.lastActivityUtc->value); else s.bindNull(9);
    s.bind(10, row.profile.createdUtc.value).bind(11, row.profile.updatedUtc.value);
    s.bind(12, str(toString(row.profile.titleSource)))
        .bind(13, row.profile.launcher)
        .bind(14, row.profile.launcherAppId)
        .bind(15, row.profile.launcherSource)
        .bind(16, row.profile.artworkSource)
        .bind(17, row.profile.artworkStamp)
        .bind(18, row.profile.readoutInCareful);
    return s.run();
}

Result<GameRow> get(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kGameColumns + " FROM games WHERE id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return notFound("game", id.toString());
    return readGameRow(st.value());
}

Result<std::optional<GameRow>> findByIdentity(Connection& db, const std::string& pathIdentity) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kGameColumns +
                               " FROM games WHERE path_identity = ? AND availability_status <> 'archived';"));
    st.value().bind(1, pathIdentity);
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<GameRow>{};
    return std::optional<GameRow>{readGameRow(st.value())};
}

static Status expectOneRow(Connection& db, const GameId& id) {
    if (db.changes() != 1) return notFound("game", id.toString());
    return Ok();
}

Status rename(Connection& db, const GameId& id, const std::string& name, TitleSource source, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET display_name = ?, title_source = ?, updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, name).bind(2, str(toString(source))).bind(3, now.value).bind(4, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status setLauncher(Connection& db, const GameId& id, const std::optional<std::string>& launcher,
                   const std::optional<std::string>& appId, const std::optional<std::string>& source, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET launcher = ?, launcher_app_id = ?, launcher_source = ?, updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, launcher).bind(2, appId).bind(3, source).bind(4, now.value).bind(5, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status setReadoutInCareful(Connection& db, const GameId& id, bool allowed, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET readout_in_careful = ?, updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, allowed).bind(2, now.value).bind(3, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status setLocation(Connection& db, const GameId& id, const std::optional<std::string>& path,
                   const std::optional<std::string>& fileId, const std::string& pathIdentity, bool rememberPath,
                   Availability availability, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET selected_path = ?, selected_file_id = ?, path_identity = ?, remember_path = ?, "
                               "availability_status = ?, updated_utc = ? WHERE id = ?;"));
    st.value()
        .bind(1, path)
        .bind(2, fileId)
        .bind(3, pathIdentity)
        .bind(4, rememberPath)
        .bind(5, str(toString(availability)))
        .bind(6, now.value)
        .bind(7, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status setAvailability(Connection& db, const GameId& id, Availability a, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET availability_status = ?, updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, str(toString(a))).bind(2, now.value).bind(3, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status setArtwork(Connection& db, const GameId& id, const std::optional<std::string>& relpath,
                  const std::optional<std::string>& source, const std::optional<std::string>& stamp, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET artwork_relpath = ?, artwork_source = ?, artwork_stamp = ?, updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, relpath).bind(2, source).bind(3, stamp).bind(4, now.value).bind(5, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status touchActivity(Connection& db, const GameId& id, UtcMicros when) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET last_activity_utc = MAX(COALESCE(last_activity_utc, 0), ?) WHERE id = ?;"));
    st.value().bind(1, when.value).bind(2, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status archive(Connection& db, const GameId& id, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE games SET selected_path = NULL, selected_file_id = NULL, remember_path = 0, availability_status = 'archived', "
                               "updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, now.value).bind(2, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Status remove(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare("DELETE FROM games WHERE id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_CHECK(st.value().run());
    return expectOneRow(db, id);
}

Result<std::vector<GameRow>> all(Connection& db) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kGameColumns + " FROM games ORDER BY display_name COLLATE NOCASE, id;"));
    std::vector<GameRow> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back(readGameRow(st.value()));
    }
    return out;
}

namespace {
std::string escapeLike(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '%' || c == '_' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}
std::string formatDouble(double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}
}  // namespace

Result<Page<GameListItem>> list(Connection& db, const GameListQuery& q) {
    const int pageSize = q.pageSize < 1 ? 1 : (q.pageSize > 200 ? 200 : q.pageSize);

    const char* sortExpr = "";
    bool textKey = false;
    bool descending = true;
    switch (q.sort) {
        case GameSort::RecentActivity: sortExpr = "COALESCE(last_activity_utc, created_utc)"; break;
        case GameSort::Name: sortExpr = "display_name COLLATE NOCASE"; textKey = true; descending = false; break;
        case GameSort::AvgFps: sortExpr = "COALESCE(avg_fps, -1.0)"; break;
        case GameSort::OnePctLow: sortExpr = "COALESCE(one_pct_low, -1.0)"; break;
        case GameSort::LastCapture: sortExpr = "COALESCE(last_capture, -1)"; break;
    }
    const char* filterSql = "1=1";
    switch (q.filter) {
        case GameFilter::All: break;
        case GameFilter::WithReports: filterSql = "report_count > 0"; break;
        case GameFilter::Inspected: filterSql = "inspected = 1"; break;
        case GameFilter::AddedOnly: filterSql = "report_count = 0 AND inspected = 0"; break;
        case GameFilter::Missing: filterSql = "availability_status = 'missing'"; break;
    }
    const bool integerKey = q.sort == GameSort::LastCapture || q.sort == GameSort::RecentActivity;

    std::string sql =
        "WITH base AS (SELECT g.id AS id, g.display_name AS display_name, g.selected_path AS selected_path, "
        "g.selected_file_id AS selected_file_id, g.path_identity AS path_identity, g.remember_path AS remember_path, "
        "g.artwork_relpath AS artwork_relpath, g.availability_status AS availability_status, "
        "g.last_activity_utc AS last_activity_utc, g.created_utc AS created_utc, g.updated_utc AS updated_utc, "
        "g.title_source AS title_source, g.launcher AS launcher, g.launcher_app_id AS launcher_app_id, "
        "g.launcher_source AS launcher_source, g.artwork_source AS artwork_source, g.artwork_stamp AS artwork_stamp, "
        "g.readout_in_careful AS readout_in_careful, "
        "(SELECT MAX(s.start_utc) FROM sessions s WHERE s.game_id = g.id AND s.state = 'completed' AND s.origin = 'local') AS last_capture, "
        "(SELECT COUNT(*) FROM sessions s WHERE s.game_id = g.id AND s.state = 'completed' AND s.origin = 'local') AS report_count, "
        "EXISTS(SELECT 1 FROM inspections i JOIN game_builds b ON b.id = i.build_id WHERE b.game_id = g.id "
        "AND i.status IN ('completed','partial')) AS inspected, "
        "(SELECT json_extract(m.metrics_json, '$.avgFps') FROM summaries m JOIN sessions s ON s.id = m.session_id "
        "WHERE s.game_id = g.id AND s.state = 'completed' AND s.kind = 'baseline' AND s.origin = 'local' AND m.domain = 'app_frame' "
        "AND m.selector = 'session' ORDER BY s.start_utc DESC LIMIT 1) AS avg_fps, "
        "(SELECT json_extract(m.metrics_json, '$.onePercentLowFps') FROM summaries m JOIN sessions s ON s.id = m.session_id "
        "WHERE s.game_id = g.id AND s.state = 'completed' AND s.kind = 'baseline' AND s.origin = 'local' AND m.domain = 'app_frame' "
        "AND m.selector = 'session' ORDER BY s.start_utc DESC LIMIT 1) AS one_pct_low, "
        "(SELECT json_extract(m.metrics_json, '$.avgFps') FROM summaries m JOIN sessions s ON s.id = m.session_id "
        "WHERE s.game_id = g.id AND s.state = 'completed' AND s.kind = 'baseline' AND s.origin = 'local' AND m.domain = 'displayed' "
        "AND m.selector = 'session' ORDER BY s.start_utc DESC LIMIT 1) AS shown_fps "
        "FROM games g WHERE (?1 = '' OR g.display_name LIKE ?2 ESCAPE '\\') AND (?6 IS NULL OR g.id = ?6)) "
        "SELECT *, " + std::string(sortExpr) + " AS sort_key FROM base WHERE " + filterSql;

    std::string cursorId;
    std::string cursorKey;
    if (q.cursor) {
        const std::string& c = *q.cursor;
        if (c.size() < 37 || c[36] != '|' || !GameId::parse(c.substr(0, 36)))
            return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The page cursor is not valid.", c);
        cursorId = c.substr(0, 36);
        cursorKey = c.substr(37);
        sql += std::string(" AND (sort_key ") + (descending ? "<" : ">") + " ?3 OR (sort_key = ?3 AND id > ?4))";
    }
    sql += std::string(" ORDER BY sort_key ") + (descending ? "DESC" : "ASC") + ", id ASC LIMIT ?5;";

    LUDORIS_TRY(st, db.prepare(sql));
    auto& s = st.value();
    s.bind(1, q.search).bind(2, "%" + escapeLike(q.search) + "%");
    if (q.cursor) {
        try {
            if (textKey) s.bind(3, cursorKey);
            else if (integerKey) s.bind(3, static_cast<std::int64_t>(std::stoll(cursorKey)));
            else s.bind(3, std::stod(cursorKey));
        } catch (const std::exception&) {
            return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The page cursor is not valid.", *q.cursor);
        }
        s.bind(4, cursorId);
    } else {
        s.bindNull(3).bindNull(4);
    }
    s.bind(5, pageSize + 1);
    if (q.only) s.bind(6, q.only->toString());
    else s.bindNull(6);

    Page<GameListItem> page;
    std::string lastKey;
    std::string lastId;
    for (;;) {
        LUDORIS_TRY(row, s.step());
        if (!row.value()) break;
        if (static_cast<int>(page.items.size()) == pageSize) {
            page.nextCursor = lastId + "|" + lastKey;
            break;
        }
        GameListItem item;
        item.profile.id = *GameId::parse(s.text(0));
        item.profile.displayName = s.text(1);
        item.profile.selectedPath = s.optText(2);
        item.profile.selectedFileId = s.optText(3);
        item.profile.rememberPath = s.i64(5) != 0;
        item.profile.artworkRelpath = s.optText(6);
        item.profile.availability = enumOr(s.text(7), Availability::Available);
        item.profile.createdUtc = UtcMicros(s.i64(9));
        item.profile.updatedUtc = UtcMicros(s.i64(10));
        readIdentity(s, 11, item.profile);
        if (auto lc = s.optI64(18)) item.lastCaptureUtc = UtcMicros(*lc);
        item.reportCount = static_cast<int>(s.i64(19));
        item.inspected = s.i64(20) != 0;
        item.avgFps = s.optF64(21);
        item.onePctLowFps = s.optF64(22);
        item.shownFps = s.optF64(23);
        const int keyCol = s.columnCount() - 1;
        lastId = item.profile.id.toString();
        if (textKey) lastKey = s.text(keyCol);
        else if (integerKey) lastKey = std::to_string(s.i64(keyCol));
        else lastKey = formatDouble(s.f64(keyCol));
        page.items.push_back(std::move(item));
    }
    return page;
}

}  // namespace games

// ================= builds =================
namespace builds {

namespace {
GameBuild readBuild(const Statement& st) {
    GameBuild b;
    b.id = *BuildId::parse(st.text(0));
    b.gameId = *GameId::parse(st.text(1));
    b.sha256 = st.optText(2);
    b.fileSize = ByteCount(st.i64(3));
    b.modifiedUtc = UtcMicros(st.i64(4));
    b.fileVersion = st.optText(5);
    b.architecture = st.optText(6);
    b.inspectedPath = st.optText(7);
    b.buildLabel = st.optText(8);
    b.inspectionRevision = static_cast<int>(st.i64(9));
    return b;
}
constexpr const char* kBuildCols =
    "id, game_id, sha256, file_size, modified_utc, file_version, architecture, inspected_path, build_label, inspection_revision";
}  // namespace

Status insert(Connection& db, const GameBuild& b, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare(std::string("INSERT INTO game_builds(") + kBuildCols + ", created_utc) VALUES(?,?,?,?,?,?,?,?,?,?,?);"));
    st.value()
        .bind(1, b.id.toString())
        .bind(2, b.gameId.toString())
        .bind(3, b.sha256)
        .bind(4, b.fileSize.value)
        .bind(5, b.modifiedUtc.value)
        .bind(6, b.fileVersion)
        .bind(7, b.architecture)
        .bind(8, b.inspectedPath)
        .bind(9, b.buildLabel)
        .bind(10, b.inspectionRevision)
        .bind(11, now.value);
    return st.value().run();
}

Result<std::optional<GameBuild>> latestForGame(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kBuildCols +
                               " FROM game_builds WHERE game_id = ? ORDER BY created_utc DESC, id LIMIT 1;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<GameBuild>{};
    return std::optional<GameBuild>{readBuild(st.value())};
}

Result<std::vector<GameBuild>> forGame(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kBuildCols + " FROM game_builds WHERE game_id = ? ORDER BY created_utc DESC, id;"));
    st.value().bind(1, id.toString());
    std::vector<GameBuild> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back(readBuild(st.value()));
    }
    return out;
}

}  // namespace builds

// ================= hardware snapshots =================
namespace snapshots {

namespace {
const char* const kKnownKeys[] = {"id",      "collectedUtc",   "osBuild",            "cpu",           "memory",       "storage",
                                  "displays", "gpus",          "driverVersions",     "capabilityStatuses", "freshnessNote", "platform"};
bool isKnownKey(const std::string& k) {
    for (const char* n : kKnownKeys)
        if (k == n) return true;
    return false;
}

// Byte counts whose companion status is not "ok" are stored as null (a missing value is never a number),
// and restored to the DTO's neutral 0 on read; the status field stays authoritative.
void nullUnavailableCounts(nlohmann::json& j, bool store) {
    const auto flip = [store](nlohmann::json& obj, const char* key, bool available) {
        if (!obj.is_object() || !obj.contains(key)) return;
        if (store && !available) obj[key] = nullptr;
        if (!store && obj[key].is_null()) obj[key] = 0;
    };
    if (j.contains("memory") && j["memory"].is_object()) {
        auto& m = j["memory"];
        const bool ok = m.value("countersStatus", "") == "ok";
        for (const char* k : {"totalPhysical", "availablePhysical", "commitTotal", "commitLimit"}) flip(m, k, ok);
    }
    if (j.contains("storage") && j["storage"].is_array()) {
        for (auto& v : j["storage"]) {
            const bool ok = v.is_object() && v.value("volumeSpaceStatus", "") == "ok";
            for (const char* k : {"volumeTotalBytes", "volumeFreeBytes"}) flip(v, k, ok);
        }
    }
}
constexpr const char* kSnapCols =
    "id, captured_utc, os_build, cpu_json, ram_json, storage_json, display_json, gpu_list_json, driver_versions_json, "
    "sources_json, capabilities_json, platform_json";

// A snapshot taken before Ludoris read the mainboard, the connections and the fans says so.
void markUnread(HardwareSnapshot& snap) {
    const std::string why = "recorded before Ludoris read this";
    const auto mark = [&](auto& value) {
        if (!value.hasValue() && value.reason.empty()) value.reason = why;
    };
    mark(snap.platform.boardManufacturer);
    mark(snap.platform.boardProduct);
    for (auto& g : snap.gpus) {
        mark(g.integrated);
        mark(g.powerLimitWatts);
        mark(g.fanCount);
        mark(g.defaultPowerLimitWatts);
        mark(g.bar1Bytes);
    }
    for (auto& d : snap.displays) {
        mark(d.connection);
        mark(d.monitorName);
    }
}

Result<HardwareSnapshot> readSnapshot(const Statement& s) {
    nlohmann::json j = nlohmann::json::object();
    j["id"] = s.text(0);
    j["collectedUtc"] = s.i64(1);
    j["osBuild"] = s.optText(2).value_or("");
    const char* names[] = {"cpu", "memory", "storage", "displays", "gpus", "driverVersions"};
    for (int i = 0; i < 6; ++i) {
        LUDORIS_TRY(col, parseJsonColumn(s.text(3 + i), names[i]));
        j[names[i]] = col.value();
    }
    LUDORIS_TRY(src, parseJsonColumn(s.text(9), "sources_json"));
    LUDORIS_TRY(caps, parseJsonColumn(s.text(10), "capabilities_json"));
    j["capabilityStatuses"] = caps.value();
    j["freshnessNote"] = src.value().value("freshnessNote", "");
    if (src.value().contains("extra"))
        for (auto it = src.value()["extra"].begin(); it != src.value()["extra"].end(); ++it) j[it.key()] = it.value();
    try {
        LUDORIS_TRY(platform, parseJsonColumn(s.text(11), "platform_json"));
        const bool platformRead = platform.value().is_object() && platform.value().contains("platform");
        if (platformRead) j["platform"] = platform.value()["platform"];
        nullUnavailableCounts(j, false);
        HardwareSnapshot snap = j.get<HardwareSnapshot>();
        if (!platformRead) markUnread(snap);
        return snap;
    } catch (const std::exception& e) {
        return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "A stored hardware snapshot could not be read.", e.what());
    }
}
}  // namespace

Status insert(Connection& db, const HardwareSnapshot& snap) {
    nlohmann::json j;
    try {
        j = snap;
    } catch (const std::exception& e) {
        return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The hardware snapshot could not be encoded.", e.what());
    }
    nullUnavailableCounts(j, true);
    nlohmann::json extra = nlohmann::json::object();
    for (auto it = j.begin(); it != j.end(); ++it)
        if (!isKnownKey(it.key())) extra[it.key()] = it.value();
    const nlohmann::json sources = {{"freshnessNote", j.value("freshnessNote", "")}, {"extra", extra}};

    LUDORIS_TRY(st, db.prepare("INSERT INTO hardware_snapshots(id, captured_utc, os_build, cpu_json, ram_json, storage_json, "
                               "display_json, gpu_list_json, driver_versions_json, sources_json, capabilities_json, platform_json, "
                               "schema_version) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,2);"));
    const nlohmann::json platform = {{"platform", j["platform"]}};
    st.value()
        .bind(1, snap.id.toString())
        .bind(2, snap.collectedUtc.value)
        .bind(3, snap.osBuild)
        .bind(4, j["cpu"].dump())
        .bind(5, j["memory"].dump())
        .bind(6, j["storage"].dump())
        .bind(7, j["displays"].dump())
        .bind(8, j["gpus"].dump())
        .bind(9, j["driverVersions"].dump())
        .bind(10, sources.dump())
        .bind(11, j["capabilityStatuses"].dump())
        .bind(12, platform.dump());
    return st.value().run();
}

Result<HardwareSnapshot> get(Connection& db, const SnapshotId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kSnapCols + " FROM hardware_snapshots WHERE id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return notFound("hardware snapshot", id.toString());
    return readSnapshot(st.value());
}

Result<Page<HardwareSnapshot>> list(Connection& db, int pageSize, const std::optional<std::string>& cursor) {
    if (pageSize < 1) pageSize = 1;
    if (pageSize > 100) pageSize = 100;
    std::string sql = std::string("SELECT ") + kSnapCols + " FROM hardware_snapshots";
    if (cursor) sql += " WHERE (captured_utc < ?1 OR (captured_utc = ?1 AND id > ?2))";
    sql += " ORDER BY captured_utc DESC, id ASC LIMIT ?3;";
    LUDORIS_TRY(st, db.prepare(sql));
    if (cursor) {
        const auto bar = cursor->find('|');
        if (bar == std::string::npos) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The page cursor is not valid.");
        try {
            st.value().bind(1, static_cast<std::int64_t>(std::stoll(cursor->substr(0, bar)))).bind(2, cursor->substr(bar + 1));
        } catch (const std::exception&) {
            return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The page cursor is not valid.");
        }
    } else {
        st.value().bindNull(1).bindNull(2);
    }
    st.value().bind(3, pageSize + 1);
    Page<HardwareSnapshot> page;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        LUDORIS_TRY(snap, readSnapshot(st.value()));
        if (static_cast<int>(page.items.size()) == pageSize) {
            const auto& last = page.items.back();
            page.nextCursor = std::to_string(last.collectedUtc.value) + "|" + last.id.toString();
            break;
        }
        page.items.push_back(std::move(snap).value());
    }
    return page;
}

Result<std::int64_t> deleteUnreferenced(Connection& db) {
    LUDORIS_TRY(st, db.prepare("DELETE FROM hardware_snapshots WHERE id NOT IN "
                               "(SELECT hardware_snapshot_id FROM sessions WHERE hardware_snapshot_id IS NOT NULL);"));
    LUDORIS_CHECK(st.value().run());
    return db.changes();
}

}  // namespace snapshots

// ================= sessions =================
namespace sessions {

namespace {
constexpr const char* kSessionCols =
    "id, game_id, build_id, hardware_snapshot_id, origin, kind, state, start_utc, end_utc, target_pid, target_creation_filetime, "
    "adapter_key, conditions_json, capture_profile_json, provider_versions_json, clock_json, active_duration_ns, frames_received, "
    "frames_lost, frames_dropped, stop_reason, completeness, owner_pid, owner_creation_filetime, label, created_utc, updated_utc";

Result<SessionRow> readSession(const Statement& s) {
    SessionRow r;
    r.id = *SessionId::parse(s.text(0));
    r.gameId = *GameId::parse(s.text(1));
    if (auto b = s.optText(2)) r.buildId = BuildId::parse(*b);
    if (auto h = s.optText(3)) r.snapshotId = SnapshotId::parse(*h);
    r.origin = enumOr(s.text(4), SessionOrigin::Local);
    r.kind = enumOr(s.text(5), SessionKind::Baseline);
    r.state = enumOr(s.text(6), CaptureState::Failed);
    if (auto v = s.optI64(7)) r.startUtc = UtcMicros(*v);
    if (auto v = s.optI64(8)) r.endUtc = UtcMicros(*v);
    r.targetPid = s.optI64(9);
    r.targetCreationFiletime = s.optI64(10);
    r.adapterKey = s.optText(11);
    LUDORIS_TRY(c1, parseJsonColumn(s.text(12), "conditions_json"));
    LUDORIS_TRY(c2, parseJsonColumn(s.text(13), "capture_profile_json"));
    LUDORIS_TRY(c3, parseJsonColumn(s.text(14), "provider_versions_json"));
    LUDORIS_TRY(c4, parseJsonColumn(s.text(15), "clock_json"));
    r.conditions = c1.value();
    r.captureProfile = c2.value();
    r.providerVersions = c3.value();
    r.clock = c4.value();
    r.activeDurationNs = s.optI64(16);
    r.framesReceived = s.optI64(17);
    r.framesLost = s.optI64(18);
    r.framesDropped = s.optI64(19);
    r.stopReason = enumOr(s.text(20), StopReason::None);
    r.completeness = s.text(21);
    r.ownerPid = s.optI64(22);
    r.ownerCreationFiletime = s.optI64(23);
    r.label = s.optText(24);
    r.createdUtc = UtcMicros(s.i64(25));
    r.updatedUtc = UtcMicros(s.i64(26));
    return r;
}

Result<std::vector<SessionRow>> collect(Statement& st) {
    std::vector<SessionRow> out;
    for (;;) {
        LUDORIS_TRY(row, st.step());
        if (!row.value()) break;
        LUDORIS_TRY(r, readSession(st));
        out.push_back(std::move(r).value());
    }
    return out;
}
}  // namespace

Status insert(Connection& db, const SessionRow& r) {
    LUDORIS_TRY(c1, checkedJson(r.conditions));
    LUDORIS_TRY(c2, checkedJson(r.captureProfile));
    LUDORIS_TRY(c3, checkedJson(r.providerVersions));
    LUDORIS_TRY(c4, checkedJson(r.clock));
    LUDORIS_TRY(st, db.prepare(std::string("INSERT INTO sessions(") + kSessionCols +
                               ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);"));
    auto& s = st.value();
    s.bind(1, r.id.toString()).bind(2, r.gameId.toString());
    if (r.buildId) s.bind(3, r.buildId->toString()); else s.bindNull(3);
    if (r.snapshotId) s.bind(4, r.snapshotId->toString()); else s.bindNull(4);
    s.bind(5, str(toString(r.origin))).bind(6, str(toString(r.kind))).bind(7, str(toString(r.state)));
    if (r.startUtc) s.bind(8, r.startUtc->value); else s.bindNull(8);
    if (r.endUtc) s.bind(9, r.endUtc->value); else s.bindNull(9);
    s.bind(10, r.targetPid)
        .bind(11, r.targetCreationFiletime)
        .bind(12, r.adapterKey)
        .bind(13, c1.value())
        .bind(14, c2.value())
        .bind(15, c3.value())
        .bind(16, c4.value())
        .bind(17, r.activeDurationNs)
        .bind(18, r.framesReceived)
        .bind(19, r.framesLost)
        .bind(20, r.framesDropped)
        .bind(21, str(toString(r.stopReason)))
        .bind(22, r.completeness)
        .bind(23, r.ownerPid)
        .bind(24, r.ownerCreationFiletime)
        .bind(25, r.label)
        .bind(26, r.createdUtc.value)
        .bind(27, r.updatedUtc.value);
    return s.run();
}

Result<SessionRow> get(Connection& db, const SessionId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kSessionCols + " FROM sessions WHERE id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return notFound("session", id.toString());
    return readSession(st.value());
}

Status setState(Connection& db, const SessionId& id, CaptureState state, StopReason reason, std::optional<UtcMicros> endUtc,
                UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("UPDATE sessions SET state = ?, stop_reason = ?, end_utc = COALESCE(?, end_utc), updated_utc = ? WHERE id = ?;"));
    st.value().bind(1, str(toString(state))).bind(2, str(toString(reason)));
    if (endUtc) st.value().bind(3, endUtc->value); else st.value().bindNull(3);
    st.value().bind(4, now.value).bind(5, id.toString());
    LUDORIS_CHECK(st.value().run());
    if (db.changes() != 1) return notFound("session", id.toString());
    return Ok();
}

Status update(Connection& db, const SessionRow& r) {
    LUDORIS_TRY(c1, checkedJson(r.conditions));
    LUDORIS_TRY(c2, checkedJson(r.captureProfile));
    LUDORIS_TRY(c3, checkedJson(r.providerVersions));
    LUDORIS_TRY(c4, checkedJson(r.clock));
    LUDORIS_TRY(st, db.prepare(
        "UPDATE sessions SET build_id = ?, hardware_snapshot_id = ?, kind = ?, state = ?, start_utc = ?, end_utc = ?, "
        "target_pid = ?, target_creation_filetime = ?, adapter_key = ?, conditions_json = ?, capture_profile_json = ?, "
        "provider_versions_json = ?, clock_json = ?, active_duration_ns = ?, frames_received = ?, frames_lost = ?, "
        "frames_dropped = ?, stop_reason = ?, completeness = ?, owner_pid = ?, owner_creation_filetime = ?, label = ?, "
        "updated_utc = ? WHERE id = ?;"));
    auto& s = st.value();
    if (r.buildId) s.bind(1, r.buildId->toString()); else s.bindNull(1);
    if (r.snapshotId) s.bind(2, r.snapshotId->toString()); else s.bindNull(2);
    s.bind(3, str(toString(r.kind))).bind(4, str(toString(r.state)));
    if (r.startUtc) s.bind(5, r.startUtc->value); else s.bindNull(5);
    if (r.endUtc) s.bind(6, r.endUtc->value); else s.bindNull(6);
    s.bind(7, r.targetPid).bind(8, r.targetCreationFiletime).bind(9, r.adapterKey).bind(10, c1.value()).bind(11, c2.value())
        .bind(12, c3.value()).bind(13, c4.value()).bind(14, r.activeDurationNs).bind(15, r.framesReceived)
        .bind(16, r.framesLost).bind(17, r.framesDropped).bind(18, str(toString(r.stopReason))).bind(19, r.completeness)
        .bind(20, r.ownerPid).bind(21, r.ownerCreationFiletime).bind(22, r.label).bind(23, r.updatedUtc.value)
        .bind(24, r.id.toString());
    LUDORIS_CHECK(s.run());
    if (db.changes() != 1) return notFound("session", r.id.toString());
    return Ok();
}

Result<std::int64_t> sid(Connection& db, const SessionId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT sid FROM sessions WHERE id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return notFound("session", id.toString());
    return st.value().i64(0);
}

Result<std::vector<SessionRow>> forGame(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kSessionCols +
                               " FROM sessions WHERE game_id = ? ORDER BY COALESCE(start_utc, created_utc) DESC, id;"));
    st.value().bind(1, id.toString());
    return collect(st.value());
}

Result<std::vector<SessionRow>> withStates(Connection& db, const std::vector<CaptureState>& states) {
    std::vector<SessionRow> out;
    for (CaptureState cs : states) {
        LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kSessionCols + " FROM sessions WHERE state = ? ORDER BY created_utc, id;"));
        st.value().bind(1, str(toString(cs)));
        LUDORIS_TRY(part, collect(st.value()));
        for (auto& r : part.value()) out.push_back(std::move(r));
    }
    return out;
}

Status setExcluded(Connection& db, const SessionId& id, bool excluded) {
    LUDORIS_TRY(st, db.prepare("UPDATE sessions SET excluded_from_analysis = ? WHERE id = ?;"));
    st.value().bind(1, static_cast<std::int64_t>(excluded ? 1 : 0)).bind(2, id.toString());
    return st.value().run();
}

Result<std::vector<std::string>> excludedForGame(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT id FROM sessions WHERE game_id = ? AND excluded_from_analysis = 1;"));
    st.value().bind(1, id.toString());
    std::vector<std::string> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back(st.value().text(0));
    }
    return out;
}

Result<std::int64_t> countForGame(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT COUNT(*) FROM sessions WHERE game_id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    (void)row;
    return st.value().i64(0);
}

Result<std::vector<std::string>> deleteWithDependents(Connection& db, const SessionId& id) {
    std::vector<std::string> relpaths;
    {
        LUDORIS_TRY(st, db.prepare("SELECT relpath FROM artifacts WHERE session_id = ?;"));
        st.value().bind(1, id.toString());
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            relpaths.push_back(st.value().text(0));
        }
    }
    const char* statements[] = {
        "DELETE FROM comparison_runs WHERE baseline_session_id = ?1 OR target_session_id = ?1;",
        "DELETE FROM estimates WHERE id IN (SELECT estimate_id FROM estimate_sources WHERE session_id = ?1);",
        "DELETE FROM sessions WHERE id = ?1;",
    };
    for (const char* sql : statements) {
        LUDORIS_TRY(st, db.prepare(sql));
        st.value().bind(1, id.toString());
        LUDORIS_CHECK(st.value().run());
    }
    return relpaths;
}

}  // namespace sessions

namespace capture_rows {

Result<std::int64_t> insertStream(Connection& db, const SessionId& session, const StreamRow& r) {
    LUDORIS_TRY(p, checkedJson(r.process));
    LUDORIS_TRY(a, checkedJson(r.attribution));
    LUDORIS_TRY(st, db.prepare("INSERT INTO session_streams(id, session_id, process_json, swapchain_key, domain, attribution_json) VALUES(?,?,?,?,?,?);"));
    st.value().bind(1, r.id).bind(2, session.toString()).bind(3, p.value()).bind(4, r.swapchainKey)
        .bind(5, str(toString(r.domain))).bind(6, a.value());
    LUDORIS_CHECK(st.value().run());
    return db.lastInsertRowid();
}

Status insertFrame(Connection& db, std::int64_t sessionSid, std::int64_t streamSid, const FrameRow& f) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO frame_rows(session_sid, stream_sid, seq, elapsed_ns, qpc_ticks, duration_ms, frame_type, "
                               "display_result, cpu_busy_ms, cpu_wait_ms, gpu_busy_ms, gpu_wait_ms, flags, ms_in_present_api, "
                               "ms_until_displayed, ms_gpu_latency, ms_gpu_time, ms_animation_error, ms_pc_latency, hybrid_present) "
                               "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);"));
    st.value().bind(1, sessionSid).bind(2, streamSid).bind(3, f.seq).bind(4, f.elapsedNs).bind(5, f.qpcTicks).bind(6, f.durationMs)
        .bind(7, str(toString(f.frameType))).bind(8, str(toString(f.displayResult))).bind(9, f.cpuBusyMs).bind(10, f.cpuWaitMs)
        .bind(11, f.gpuBusyMs).bind(12, f.gpuWaitMs).bind(13, f.flags).bind(14, f.inPresentApiMs).bind(15, f.untilDisplayedMs)
        .bind(16, f.gpuLatencyMs).bind(17, f.gpuTimeMs).bind(18, f.animationErrorMs).bind(19, f.pcLatencyMs)
        .bind(20, f.hybridPresent ? std::optional<std::int64_t>(*f.hybridPresent ? 1 : 0) : std::nullopt);
    return st.value().run();
}

Status insertChannel(Connection& db, std::int64_t sessionSid, const ChannelRow& c) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO sensor_channels(session_sid, channel_id, scope, entity_id, metric, unit, source) VALUES(?,?,?,?,?,?,?);"));
    st.value().bind(1, sessionSid).bind(2, c.channelId).bind(3, str(toString(c.scope))).bind(4, c.entityId).bind(5, c.metric)
        .bind(6, c.unit).bind(7, c.source);
    return st.value().run();
}

Status insertSensor(Connection& db, std::int64_t sessionSid, const SensorRow& s) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO sensor_rows(session_sid, channel_id, seq, start_ns, end_ns, value, status, reason) VALUES(?,?,?,?,?,?,?,?);"));
    st.value().bind(1, sessionSid).bind(2, s.channelId).bind(3, s.seq).bind(4, s.startNs).bind(5, s.endNs).bind(6, s.value)
        .bind(7, str(toString(s.status)));
    if (s.reason.empty()) st.value().bindNull(8); else st.value().bind(8, s.reason);
    return st.value().run();
}

Status insertEvent(Connection& db, const SessionId& session, const EventRow& e) {
    LUDORIS_TRY(v, checkedJson(e.value));
    LUDORIS_TRY(st, db.prepare("INSERT INTO events(id, session_id, kind, start_ns, end_ns, value_json, quality) VALUES(?,?,?,?,?,?,?);"));
    st.value().bind(1, e.id).bind(2, session.toString()).bind(3, e.kind).bind(4, e.startNs).bind(5, e.endNs).bind(6, v.value())
        .bind(7, e.quality);
    return st.value().run();
}

Status insertPresentRun(Connection& db, std::int64_t streamSid, const PresentRunRow& r) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO stream_present_modes(stream_sid, first_seq, last_seq, present_mode, sync_interval, "
                               "allows_tearing, present_flags) VALUES(?,?,?,?,?,?,?);"));
    st.value().bind(1, streamSid).bind(2, r.firstSeq).bind(3, r.lastSeq).bind(4, str(toString(r.info.mode)));
    if (r.info.syncInterval) st.value().bind(5, static_cast<std::int64_t>(*r.info.syncInterval)); else st.value().bindNull(5);
    if (r.info.allowsTearing) st.value().bind(6, static_cast<std::int64_t>(*r.info.allowsTearing ? 1 : 0)); else st.value().bindNull(6);
    if (r.info.flags) st.value().bind(7, static_cast<std::int64_t>(*r.info.flags)); else st.value().bindNull(7);
    return st.value().run();
}

Result<std::int64_t> frameCount(Connection& db, const SessionId& session) {
    LUDORIS_TRY(st, db.prepare("SELECT COUNT(*) FROM frame_intervals WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?);"));
    st.value().bind(1, session.toString());
    LUDORIS_TRY(row, st.value().step());
    (void)row;
    return st.value().i64(0);
}

Result<std::int64_t> sensorCount(Connection& db, const SessionId& session) {
    LUDORIS_TRY(st, db.prepare("SELECT COUNT(*) FROM sensor_samples WHERE session_sid = (SELECT sid FROM sessions WHERE id = ?);"));
    st.value().bind(1, session.toString());
    LUDORIS_TRY(row, st.value().step());
    (void)row;
    return st.value().i64(0);
}

}  // namespace capture_rows

// ================= facts =================
namespace games {

Result<std::optional<SettingsFileRow>> settingsFile(Connection& db, const GameId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT path, source FROM game_settings_files WHERE game_id = ?;"));
    st.value().bind(1, id.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<SettingsFileRow>();
    return std::optional<SettingsFileRow>(SettingsFileRow{st.value().text(0), st.value().text(1)});
}

Status setSettingsFile(Connection& db, const GameId& id, const std::optional<std::string>& path) {
    if (!path) {
        LUDORIS_TRY(chosen, db.prepare("DELETE FROM game_settings_files WHERE game_id = ? AND source = 'player';"));
        chosen.value().bind(1, id.toString());
        LUDORIS_CHECK(chosen.value().run());
        LUDORIS_TRY(found, db.prepare("UPDATE game_settings_files SET source = 'declined' WHERE game_id = ? AND source = 'found';"));
        found.value().bind(1, id.toString());
        return found.value().run();
    }
    LUDORIS_TRY(st, db.prepare("INSERT INTO game_settings_files(game_id, path, source) VALUES(?, ?, 'player') "
                               "ON CONFLICT(game_id) DO UPDATE SET path = excluded.path, source = 'player';"));
    st.value().bind(1, id.toString()).bind(2, *path);
    return st.value().run();
}

Status rememberFoundSettingsFile(Connection& db, const GameId& id, const std::string& path) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO game_settings_files(game_id, path, source) VALUES(?, ?, 'found') "
                               "ON CONFLICT(game_id) DO UPDATE SET path = excluded.path WHERE source = 'found';"));
    st.value().bind(1, id.toString()).bind(2, path);
    return st.value().run();
}

Result<std::optional<GameId>> gameForProgram(Connection& db, const std::string& programPath) {
    LUDORIS_TRY(st, db.prepare("SELECT id FROM games WHERE selected_path = ? COLLATE NOCASE LIMIT 1;"));
    st.value().bind(1, programPath);
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<GameId>();
    return std::optional<GameId>(GameId::parse(st.value().text(0)));
}

}  // namespace games

namespace facts {

Status insert(Connection& db, const SessionId& session, const FactRow& f) {
    LUDORIS_TRY(v, checkedJson(f.value));
    LUDORIS_TRY(st, db.prepare("INSERT INTO session_facts(session_id, kind, seq, value_json) VALUES(?,?,?,?);"));
    st.value().bind(1, session.toString()).bind(2, f.kind).bind(3, f.seq).bind(4, v.value());
    return st.value().run();
}

Status append(Connection& db, const SessionId& session, const std::string& kind, const nlohmann::json& value) {
    LUDORIS_TRY(st, db.prepare("SELECT COALESCE(MAX(seq) + 1, 0) FROM session_facts WHERE session_id = ? AND kind = ?;"));
    st.value().bind(1, session.toString()).bind(2, kind);
    LUDORIS_TRY(row, st.value().step());
    (void)row;
    return insert(db, session, FactRow{kind, st.value().i64(0), value});
}

Result<std::vector<FactRow>> forSession(Connection& db, const SessionId& session, const std::string& kind) {
    LUDORIS_TRY(st, db.prepare(kind.empty()
                                   ? "SELECT kind, seq, value_json FROM session_facts WHERE session_id = ?1 ORDER BY kind, seq;"
                                   : "SELECT kind, seq, value_json FROM session_facts WHERE session_id = ?1 AND kind = ?2 ORDER BY kind, seq;"));
    st.value().bind(1, session.toString());
    if (!kind.empty()) st.value().bind(2, kind);
    std::vector<FactRow> rows;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        FactRow f;
        f.kind = st.value().text(0);
        f.seq = st.value().i64(1);
        f.value = nlohmann::json::parse(st.value().text(2), nullptr, false);
        if (f.value.is_discarded()) f.value = nlohmann::json::object();
        rows.push_back(std::move(f));
    }
    return rows;
}

Status removeKind(Connection& db, const SessionId& session, const std::string& kind) {
    LUDORIS_TRY(st, db.prepare("DELETE FROM session_facts WHERE session_id = ? AND kind = ?;"));
    st.value().bind(1, session.toString()).bind(2, kind);
    return st.value().run();
}

}  // namespace facts

// ================= guided experiments =================
namespace experiments {

namespace {
constexpr const char* kColumns = "SELECT id, game_id, question, baseline_session_id, candidate_session_id, verdict_json, created_utc "
                                 "FROM experiments ";

Result<ExperimentRow> read(Statement& st) {
    ExperimentRow e;
    e.id = st.text(0);
    const auto game = GameId::parse(st.text(1));
    const auto baseline = SessionId::parse(st.text(3));
    if (!game || !baseline) return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "A stored experiment cannot be read.");
    e.gameId = *game;
    e.question = st.text(2);
    e.baseline = *baseline;
    if (const auto candidate = st.optText(4)) e.candidate = SessionId::parse(*candidate);
    if (const auto verdict = st.optText(5)) e.verdict = nlohmann::json::parse(*verdict, nullptr, false);
    e.createdUtc = UtcMicros{st.i64(6)};
    return e;
}

Result<std::vector<ExperimentRow>> rows(Connection& db, const std::string& where, const std::string& key) {
    LUDORIS_TRY(st, db.prepare(std::string(kColumns) + where));
    st.value().bind(1, key);
    std::vector<ExperimentRow> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) return out;
        LUDORIS_TRY(e, read(st.value()));
        out.push_back(std::move(e.value()));
    }
}
}  // namespace

Status insert(Connection& db, const ExperimentRow& e) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO experiments(id, game_id, question, baseline_session_id, created_utc) VALUES(?,?,?,?,?);"));
    st.value().bind(1, e.id).bind(2, e.gameId.toString()).bind(3, e.question).bind(4, e.baseline.toString()).bind(5, e.createdUtc.value);
    return st.value().run();
}

Status finish(Connection& db, const std::string& id, const SessionId& candidate, const nlohmann::json& verdict) {
    LUDORIS_TRY(st, db.prepare("UPDATE experiments SET candidate_session_id = ?, verdict_json = ? WHERE id = ?;"));
    st.value().bind(1, candidate.toString()).bind(2, verdict.dump()).bind(3, id);
    return st.value().run();
}

Result<std::optional<ExperimentRow>> get(Connection& db, const std::string& id) {
    LUDORIS_TRY(found, rows(db, "WHERE id = ?;", id));
    if (found.value().empty()) return std::optional<ExperimentRow>();
    return std::optional<ExperimentRow>(std::move(found.value().front()));
}

Result<std::vector<ExperimentRow>> forGame(Connection& db, const GameId& game) {
    return rows(db, "WHERE game_id = ? ORDER BY created_utc, id;", game.toString());
}

Status remove(Connection& db, const std::string& id) {
    LUDORIS_TRY(st, db.prepare("DELETE FROM experiments WHERE id = ?;"));
    st.value().bind(1, id);
    return st.value().run();
}

}  // namespace experiments

// ================= artifacts =================
namespace artifacts {

namespace {
constexpr const char* kArtifactCols = "id, session_id, relpath, kind, byte_size, sha256, retention, created_utc, status";

ArtifactRow readArtifact(const Statement& s) {
    ArtifactRow a;
    a.id = *ArtifactId::parse(s.text(0));
    if (auto sid = s.optText(1)) a.sessionId = SessionId::parse(*sid);
    a.relpath = s.text(2);
    a.kind = enumOr(s.text(3), ArtifactKind::Other);
    a.byteSize = s.i64(4);
    a.sha256 = s.text(5);
    a.retention = enumOr(s.text(6), ArtifactRetention::Keep);
    a.createdUtc = UtcMicros(s.i64(7));
    a.status = enumOr(s.text(8), ArtifactStatus::Present);
    return a;
}

Result<std::vector<ArtifactRow>> collect(Statement& st) {
    std::vector<ArtifactRow> out;
    for (;;) {
        LUDORIS_TRY(row, st.step());
        if (!row.value()) break;
        out.push_back(readArtifact(st));
    }
    return out;
}
}  // namespace

Status insert(Connection& db, const ArtifactRow& a) {
    LUDORIS_TRY(st, db.prepare(std::string("INSERT INTO artifacts(") + kArtifactCols + ") VALUES(?,?,?,?,?,?,?,?,?);"));
    st.value().bind(1, a.id.toString());
    if (a.sessionId) st.value().bind(2, a.sessionId->toString()); else st.value().bindNull(2);
    st.value()
        .bind(3, a.relpath)
        .bind(4, str(toString(a.kind)))
        .bind(5, a.byteSize)
        .bind(6, a.sha256)
        .bind(7, str(toString(a.retention)))
        .bind(8, a.createdUtc.value)
        .bind(9, str(toString(a.status)));
    return st.value().run();
}

Result<std::vector<ArtifactRow>> forSession(Connection& db, const SessionId& id) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kArtifactCols + " FROM artifacts WHERE session_id = ? ORDER BY relpath;"));
    st.value().bind(1, id.toString());
    return collect(st.value());
}

Result<std::vector<ArtifactRow>> all(Connection& db) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kArtifactCols + " FROM artifacts ORDER BY relpath;"));
    return collect(st.value());
}

Result<std::optional<ArtifactRow>> findByRelpath(Connection& db, const std::string& relpath) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + kArtifactCols + " FROM artifacts WHERE relpath = ?;"));
    st.value().bind(1, relpath);
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<ArtifactRow>{};
    return std::optional<ArtifactRow>{readArtifact(st.value())};
}

Status setStatus(Connection& db, const ArtifactId& id, ArtifactStatus status) {
    LUDORIS_TRY(st, db.prepare("UPDATE artifacts SET status = ? WHERE id = ?;"));
    st.value().bind(1, str(toString(status))).bind(2, id.toString());
    return st.value().run();
}

Status remove(Connection& db, const ArtifactId& id) {
    LUDORIS_TRY(st, db.prepare("DELETE FROM artifacts WHERE id = ?;"));
    st.value().bind(1, id.toString());
    return st.value().run();
}

}  // namespace artifacts

// ================= operations =================
namespace operations {

Result<OperationId> begin(Connection& db, const std::string& kind, UtcMicros now) {
    const OperationId id = newId<OperationTag>();
    LUDORIS_TRY(st, db.prepare("INSERT INTO operations(id, kind, status, created_utc) VALUES(?,?, 'running', ?);"));
    st.value().bind(1, id.toString()).bind(2, kind).bind(3, now.value);
    LUDORIS_CHECK(st.value().run());
    return id;
}

Status finish(Connection& db, const OperationId& id, bool succeeded, const std::optional<Error>& error,
              const nlohmann::json& detail, UtcMicros now) {
    std::optional<std::string> errorJson;
    if (error) errorJson = nlohmann::json(*error).dump();
    LUDORIS_TRY(st, db.prepare("UPDATE operations SET status = ?, finished_utc = ?, error_json = ?, detail_json = ? WHERE id = ?;"));
    st.value()
        .bind(1, succeeded ? "succeeded" : "failed")
        .bind(2, now.value)
        .bind(3, errorJson)
        .bind(4, detail.dump())
        .bind(5, id.toString());
    return st.value().run();
}

}  // namespace operations

namespace protection {

Status record(Connection& db, const GameId& game, const std::string& productId, const std::string& source, UtcMicros now) {
    LUDORIS_TRY(st, db.prepare("INSERT INTO game_protection(game_id, product_id, source, first_seen_utc, last_seen_utc) "
                               "VALUES(?,?,?,?,?) ON CONFLICT(game_id, product_id, source) DO UPDATE SET last_seen_utc = excluded.last_seen_utc;"));
    st.value().bind(1, game.toString()).bind(2, productId).bind(3, source).bind(4, now.value).bind(5, now.value);
    return st.value().run();
}

Status replaceSource(Connection& db, const GameId& game, const std::string& source, const std::vector<std::string>& productIds, UtcMicros now) {
    LUDORIS_TRY(existing, forGame(db, game));
    for (const auto& row : existing.value()) {
        if (row.source != source || std::find(productIds.begin(), productIds.end(), row.productId) != productIds.end()) continue;
        LUDORIS_TRY(st, db.prepare("DELETE FROM game_protection WHERE game_id = ? AND product_id = ? AND source = ?;"));
        st.value().bind(1, game.toString()).bind(2, row.productId).bind(3, source);
        LUDORIS_CHECK(st.value().run());
    }
    for (const auto& id : productIds) LUDORIS_CHECK(record(db, game, id, source, now));
    return Ok();
}

Result<std::vector<ProtectionRow>> forGame(Connection& db, const GameId& game) {
    LUDORIS_TRY(st, db.prepare("SELECT product_id, source, first_seen_utc, last_seen_utc FROM game_protection WHERE game_id = ? "
                               "ORDER BY product_id, source;"));
    st.value().bind(1, game.toString());
    std::vector<ProtectionRow> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) return out;
        out.push_back({st.value().text(0), st.value().text(1), UtcMicros{st.value().i64(2)}, UtcMicros{st.value().i64(3)}});
    }
}

}  // namespace protection

}  // namespace ludoris::storage
