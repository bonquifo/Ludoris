#pragma once
// Repositories: stateless functions over a Connection. Callers hold the store mutex (Store::Guard) and decide
// transaction boundaries. All SQL is parameterized.
#include "../domain/dto/capture.h"
#include "../domain/dto/game.h"
#include "../domain/dto/hardware.h"
#include "sqlite.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris {

enum class GameSort { RecentActivity, Name, AvgFps, OnePctLow, LastCapture };
LUDORIS_ENUM(GameSort, {GameSort::RecentActivity, "recent_activity"}, {GameSort::Name, "name"},
             {GameSort::AvgFps, "avg_fps"}, {GameSort::OnePctLow, "one_pct_low"}, {GameSort::LastCapture, "last_capture"})
enum class GameFilter { All, WithReports, Inspected, AddedOnly, Missing };
LUDORIS_ENUM(GameFilter, {GameFilter::All, "all"}, {GameFilter::WithReports, "with_reports"},
             {GameFilter::Inspected, "inspected"}, {GameFilter::AddedOnly, "added_only"}, {GameFilter::Missing, "missing"})


enum class ArtifactKind { FrameChunk, SensorChunk, RawEtl, RawCsv, ExportJson, ExportCsv, ExportHtml, Artwork, Other };
LUDORIS_ENUM(ArtifactKind, {ArtifactKind::FrameChunk, "frame_chunk"}, {ArtifactKind::SensorChunk, "sensor_chunk"},
             {ArtifactKind::RawEtl, "raw_etl"}, {ArtifactKind::RawCsv, "raw_csv"}, {ArtifactKind::ExportJson, "export_json"},
             {ArtifactKind::ExportCsv, "export_csv"}, {ArtifactKind::ExportHtml, "export_html"},
             {ArtifactKind::Artwork, "artwork"}, {ArtifactKind::Other, "other"})
enum class ArtifactRetention { Keep, Ephemeral, UserExport };
LUDORIS_ENUM(ArtifactRetention, {ArtifactRetention::Keep, "keep"}, {ArtifactRetention::Ephemeral, "ephemeral"},
             {ArtifactRetention::UserExport, "user_export"})
enum class ArtifactStatus { Present, Missing, Corrupt, Purged };
LUDORIS_ENUM(ArtifactStatus, {ArtifactStatus::Present, "present"}, {ArtifactStatus::Missing, "missing"},
             {ArtifactStatus::Corrupt, "corrupt"}, {ArtifactStatus::Purged, "purged"})


}  // namespace ludoris

namespace ludoris::storage {

inline constexpr const char* kWholeSessionSelector = "session";

template <class T>
struct Page {
    std::vector<T> items;
    std::optional<std::string> nextCursor;   // opaque; pass back to continue
};

// ---- games ----
struct GameRow {
    GameProfile profile;
    std::string pathIdentity;                 // hash of the file identity (never the path)
    std::optional<UtcMicros> lastActivityUtc;
};

struct GameListQuery {
    std::string search;
    GameSort sort = GameSort::RecentActivity;
    GameFilter filter = GameFilter::All;
    int pageSize = 50;                        // 1..200
    std::optional<std::string> cursor;
    std::optional<GameId> only;               // just this game, when it matches the rest
};

struct GameListItem {
    GameProfile profile;
    std::optional<UtcMicros> lastCaptureUtc;
    int reportCount = 0;
    bool inspected = false;
    std::optional<double> avgFps;             // newest completed baseline session summary; absent = no data (never 0)
    std::optional<double> onePctLowFps;
    std::optional<double> shownFps;           // frames that reached the screen, same session as avgFps
};

namespace games {
Status insert(Connection& db, const GameRow& row);
Result<GameRow> get(Connection& db, const GameId& id);
Result<std::optional<GameRow>> findByIdentity(Connection& db, const std::string& pathIdentity);
Status rename(Connection& db, const GameId& id, const std::string& name, TitleSource source, UtcMicros now);
Status setLauncher(Connection& db, const GameId& id, const std::optional<std::string>& launcher,
                   const std::optional<std::string>& appId, const std::optional<std::string>& source, UtcMicros now);
Status setReadoutInCareful(Connection& db, const GameId& id, bool allowed, UtcMicros now);
Status setLocation(Connection& db, const GameId& id, const std::optional<std::string>& path,
                   const std::optional<std::string>& fileId, const std::string& pathIdentity, bool rememberPath,
                   Availability availability, UtcMicros now);
Status setAvailability(Connection& db, const GameId& id, Availability a, UtcMicros now);
Status setArtwork(Connection& db, const GameId& id, const std::optional<std::string>& relpath,
                  const std::optional<std::string>& source, const std::optional<std::string>& stamp, UtcMicros now);
Status touchActivity(Connection& db, const GameId& id, UtcMicros when);
Status archive(Connection& db, const GameId& id, UtcMicros now);   // clears path, keeps reports
Status remove(Connection& db, const GameId& id);
// The settings file remembered for a game, and where it came from: "player", "found" or "declined".
struct SettingsFileRow {
    std::string path;
    std::string source;
};
Result<std::optional<SettingsFileRow>> settingsFile(Connection& db, const GameId& id);
// The player's choice. nullopt forgets it: a chosen file is removed; a found one is marked "declined".
Status setSettingsFile(Connection& db, const GameId& id, const std::optional<std::string>& path);
// Remembers a file Ludoris located. Never replaces the player's choice or an earlier refusal.
Status rememberFoundSettingsFile(Connection& db, const GameId& id, const std::string& path);
// The library game a recorded program belongs to.
Result<std::optional<GameId>> gameForProgram(Connection& db, const std::string& programPath);
Result<Page<GameListItem>> list(Connection& db, const GameListQuery& q);
Result<std::vector<GameRow>> all(Connection& db);
}  // namespace games

// ---- builds ----
namespace builds {
Status insert(Connection& db, const GameBuild& b, UtcMicros now);
Result<std::optional<GameBuild>> latestForGame(Connection& db, const GameId& id);
Result<std::vector<GameBuild>> forGame(Connection& db, const GameId& id);
}  // namespace builds

// ---- hardware snapshots (insert-only; a trigger rejects updates) ----
namespace snapshots {
Status insert(Connection& db, const HardwareSnapshot& s);
Result<HardwareSnapshot> get(Connection& db, const SnapshotId& id);
Result<Page<HardwareSnapshot>> list(Connection& db, int pageSize, const std::optional<std::string>& cursor);
Result<std::int64_t> deleteUnreferenced(Connection& db);
}  // namespace snapshots

// ---- sessions (state and identity; frame/sensor persistence arrives with capture) ----
struct SessionRow {
    SessionId id;
    GameId gameId;
    std::optional<BuildId> buildId;
    std::optional<SnapshotId> snapshotId;
    SessionOrigin origin = SessionOrigin::Local;
    SessionKind kind = SessionKind::Baseline;
    CaptureState state = CaptureState::Preflight;
    std::optional<UtcMicros> startUtc;
    std::optional<UtcMicros> endUtc;
    std::optional<std::int64_t> targetPid;
    std::optional<std::int64_t> targetCreationFiletime;
    std::optional<std::string> adapterKey;
    nlohmann::json conditions = nlohmann::json::object();
    nlohmann::json captureProfile = nlohmann::json::object();
    nlohmann::json providerVersions = nlohmann::json::object();
    nlohmann::json clock = nlohmann::json::object();
    std::optional<std::int64_t> activeDurationNs;
    std::optional<std::int64_t> framesReceived;
    std::optional<std::int64_t> framesLost;
    std::optional<std::int64_t> framesDropped;
    StopReason stopReason = StopReason::None;
    std::string completeness = "unknown";
    std::optional<std::int64_t> ownerPid;
    std::optional<std::int64_t> ownerCreationFiletime;
    std::optional<std::string> label;
    UtcMicros createdUtc;
    UtcMicros updatedUtc;
};

namespace sessions {
Status insert(Connection& db, const SessionRow& s);
Result<SessionRow> get(Connection& db, const SessionId& id);
Status setState(Connection& db, const SessionId& id, CaptureState state, StopReason reason, std::optional<UtcMicros> endUtc,
                UtcMicros now);
// Rewrites every mutable column (state, times, target, adapter, JSON blobs, counters, stop reason, completeness, owner,
// label). id, game, origin and created time never change.
Status update(Connection& db, const SessionRow& s);
// Surrogate integer key of the session (used by the detail tables).
Result<std::int64_t> sid(Connection& db, const SessionId& id);
Result<std::vector<SessionRow>> forGame(Connection& db, const GameId& id);
// Whether the player leaves a recording out of the game analysis, and which recordings of a game are left out.
Status setExcluded(Connection& db, const SessionId& id, bool excluded);
Result<std::vector<std::string>> excludedForGame(Connection& db, const GameId& id);
Result<std::vector<SessionRow>> withStates(Connection& db, const std::vector<CaptureState>& states);
Result<std::int64_t> countForGame(Connection& db, const GameId& id);
// Removes comparison_runs/estimates that depend on the session, then the session (detail rows cascade).
// Returns the owned relative paths of the session's artifacts (rows are removed; delete the files after commit).
Result<std::vector<std::string>> deleteWithDependents(Connection& db, const SessionId& id);
}  // namespace sessions

// ---- capture detail rows (written once, in one transaction, when a session is finalized) ----
struct StreamRow {
    std::string id;                 // UUID text
    nlohmann::json process = nlohmann::json::object();
    std::string swapchainKey;
    FrameDomain domain = FrameDomain::AppFrame;
    nlohmann::json attribution = nlohmann::json::object();
};
struct FrameRow {
    std::int64_t seq = 0;
    std::int64_t elapsedNs = 0;
    std::optional<std::int64_t> qpcTicks;
    double durationMs = 0;
    FrameType frameType = FrameType::Unknown;
    DisplayOutcome displayResult = DisplayOutcome::Unknown;
    std::optional<double> cpuBusyMs, cpuWaitMs, gpuBusyMs, gpuWaitMs;
    std::optional<double> inPresentApiMs, untilDisplayedMs, gpuLatencyMs, gpuTimeMs, animationErrorMs;
    std::optional<double> pcLatencyMs;             // the game's PC Latency events, when it sends them
    std::optional<bool> hybridPresent;             // the frame was copied between graphics adapters
    std::int64_t flags = 0;
};
// A run of consecutive frames of one stream presented the same way.
struct PresentRunRow {
    std::int64_t firstSeq = 0;
    std::int64_t lastSeq = 0;
    PresentInfo info;
};
struct ChannelRow {
    std::int64_t channelId = 0;
    MetricScope scope = MetricScope::System;
    std::string entityId, metric, unit, source;
};
struct SensorRow {
    std::int64_t channelId = 0;
    std::int64_t seq = 0;
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    std::optional<double> value;    // present exactly when status == ok
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
};
struct EventRow {
    std::string id;
    std::string kind;
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    nlohmann::json value = nlohmann::json::object();
    std::string quality = "ok";
};

namespace capture_rows {
Result<std::int64_t> insertStream(Connection& db, const SessionId& session, const StreamRow& s);   // returns stream sid
// One row at a time, without packing: recordings are written with packed::Writer.
Status insertFrame(Connection& db, std::int64_t sessionSid, std::int64_t streamSid, const FrameRow& f);
Status insertChannel(Connection& db, std::int64_t sessionSid, const ChannelRow& c);
Status insertSensor(Connection& db, std::int64_t sessionSid, const SensorRow& s);
Status insertEvent(Connection& db, const SessionId& session, const EventRow& e);
Status insertPresentRun(Connection& db, std::int64_t streamSid, const PresentRunRow& r);
Result<std::int64_t> frameCount(Connection& db, const SessionId& session);
Result<std::int64_t> sensorCount(Connection& db, const SessionId& session);
}  // namespace capture_rows

// ---- facts observed about a recording (threads, display mode, settings and so on) ----
struct FactRow {
    std::string kind;
    std::int64_t seq = 0;
    nlohmann::json value = nlohmann::json::object();
};
namespace facts {
Status insert(Connection& db, const SessionId& session, const FactRow& f);
// Adds after the facts of the same kind already stored.
Status append(Connection& db, const SessionId& session, const std::string& kind, const nlohmann::json& value);
// All facts of a session in (kind, seq) order, or only one kind.
Result<std::vector<FactRow>> forSession(Connection& db, const SessionId& session, const std::string& kind = {});
Status removeKind(Connection& db, const SessionId& session, const std::string& kind);
}  // namespace facts

// ---- guided experiments ----
struct ExperimentRow {
    std::string id;
    GameId gameId;
    std::string question;
    SessionId baseline;
    std::optional<SessionId> candidate;
    nlohmann::json verdict;            // null until both runs were compared
    UtcMicros createdUtc;
};
namespace experiments {
Status insert(Connection& db, const ExperimentRow& e);
Status finish(Connection& db, const std::string& id, const SessionId& candidate, const nlohmann::json& verdict);
Result<std::optional<ExperimentRow>> get(Connection& db, const std::string& id);
Result<std::vector<ExperimentRow>> forGame(Connection& db, const GameId& game);   // oldest first
Status remove(Connection& db, const std::string& id);
}  // namespace experiments

// ---- artifacts ----
struct ArtifactRow {
    ArtifactId id;
    std::optional<SessionId> sessionId;
    std::string relpath;       // forward slashes, relative to the data root
    ArtifactKind kind = ArtifactKind::Other;
    std::int64_t byteSize = 0;
    std::string sha256;
    ArtifactRetention retention = ArtifactRetention::Keep;
    UtcMicros createdUtc;
    ArtifactStatus status = ArtifactStatus::Present;
};
namespace artifacts {
Status insert(Connection& db, const ArtifactRow& a);
Result<std::vector<ArtifactRow>> forSession(Connection& db, const SessionId& id);
Result<std::vector<ArtifactRow>> all(Connection& db);
Result<std::optional<ArtifactRow>> findByRelpath(Connection& db, const std::string& relpath);
Status setStatus(Connection& db, const ArtifactId& id, ArtifactStatus status);
Status remove(Connection& db, const ArtifactId& id);
}  // namespace artifacts

// ---- operations ----
namespace operations {
Result<OperationId> begin(Connection& db, const std::string& kind, UtcMicros now);
Status finish(Connection& db, const OperationId& id, bool succeeded, const std::optional<Error>& error,
              const nlohmann::json& detail, UtcMicros now);
}  // namespace operations

// ---- anti-cheat seen with a game (files in its folder, or the program that started it) ----
struct ProtectionRow {
    std::string productId;
    std::string source;             // install_folder | launch_parent
    UtcMicros firstSeenUtc;
    UtcMicros lastSeenUtc;
};
namespace protection {
Status record(Connection& db, const GameId& game, const std::string& productId, const std::string& source, UtcMicros now);
// Makes the rows of one source exactly `productIds`, keeping when each was first seen.
Status replaceSource(Connection& db, const GameId& game, const std::string& source, const std::vector<std::string>& productIds, UtcMicros now);
Result<std::vector<ProtectionRow>> forGame(Connection& db, const GameId& game);
}  // namespace protection

}  // namespace ludoris::storage
