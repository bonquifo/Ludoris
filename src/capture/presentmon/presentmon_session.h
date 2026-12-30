#pragma once
// B3.4: one PresentMon console process capturing one target PID, streamed into an ICaptureSink.
//
// Lifecycle (one object per capture, not reusable):
//   PresentMonSession s(config);
//   Status st = s.start();     // verifies the binary, calls beforeStart(sessionName), launches PresentMon, confirms it started
//   ...                        // a reader thread drains the stdout pipe continuously: parse -> normalize -> sink
//   auto r = s.stop();         // graceful by default; falls back to terminating the owned helper (marked forced)
//
// Rules (see MASTER_PLAN 3.4a): PresentMon is the pinned, verified binary run with an exact argument vector, always for one
// PID. Ludoris never uses --restart_as_admin, --track_frame_type, --exclude_dropped, --hotkey, --stop_existing_session,
// --multi_csv or --terminate_on_proc_exit. The ETW session is named Ludoris-PM-<sessionId>; only that name is ever stopped.
// The game is never started or touched by this class.
#include "../capture_events.h"
#include "../../platform/owned_process.h"
#include "frame_normalizer.h"
#include "stream_registry.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::capture::presentmon {

// The exact argument vector of MASTER_PLAN 3.4a for one PID. `recordLimitSeconds + 60` is the self-termination safety net;
// with no limit (0) it is a day. (Ludoris's job object ends PresentMon if Ludoris itself ends.)
std::vector<std::wstring> buildPresentMonArguments(std::uint32_t pid, const std::string& sessionName, int recordLimitSeconds,
                                                   bool trackPcLatency = false, bool trackHybridPresent = false);
std::string presentMonSessionName(const SessionId& id);   // "Ludoris-PM-<sessionId>"

// Maps a PresentMon exit code and its stderr text to an error. 0 returns nullopt.
//   6 -> rights_denied (stderr says access denied) | session_conflict (stderr says the session already exists) |
//        provider_failure (reason not recognised); 1 -> invalid_argument; 7 and everything else -> provider_failure.
std::optional<Error> mapPresentMonExit(std::uint32_t exitCode, const std::string& stderrText);

enum class PresentMonState { NotStarted, Running, Stopping, Stopped, Failed };
std::string_view toString(PresentMonState s);

struct PresentMonConfig {
    std::filesystem::path binaryPath;          // the pinned PresentMon console binary (full path)
    SessionId sessionId;                       // names the ETW session: Ludoris-PM-<sessionId>
    ProcessIdentity target;                    // pid is the --process_id; the rest is copied into every FrameSample
    SessionClock clock = SessionClock::fromMetadata(ClockMetadata{});
    ICaptureSink* sink = nullptr;              // not owned; must outlive the session. Calls must never block.
    int recordLimitSeconds = 0;
    bool trackPcLatency = false;
    bool trackHybridPresent = false;

    // Called with the session name BEFORE PresentMon is launched, so the caller can record it (the `operations` table) and a
    // later recovery can stop only sessions Ludoris created. A failure aborts start().
    std::function<Status(const std::string& sessionName)> beforeStart;
    // Called first thing in start(); typically `[&] { return verifyPresentMonBinary(envConfig); }`. Empty = trust binaryPath.
    std::function<Status()> verifyBinary;

    std::filesystem::path rawCsvPath;          // non-empty: the raw stdout bytes are also written here (retain_raw only)
    std::chrono::milliseconds startupGrace{1500};         // how long start() watches for an immediate failure (exit 6 ...)
    std::chrono::milliseconds gracefulStopTimeout{10000};
    std::int64_t qpcToleranceTicks = 0;
    StreamRegistryOptions streamOptions;

    // Test hook: replaces the PresentMon argument vector so the reader pipeline can run against a self-owned helper.
    // Never set in production code.
    std::optional<std::vector<std::wstring>> argumentsOverride;
};

enum class StopKind { Graceful, Forced, AlreadyEnded, ProviderFailed };
std::string_view toString(StopKind k);

struct StopResult {
    StopKind kind = StopKind::Graceful;
    std::optional<std::uint32_t> exitCode;
    // From the ControlTraceW call (or the terminate) until the reader reached end of stream.
    std::chrono::milliseconds shutdownLatency{0};
    // From the ControlTraceW call until the helper process exited (graceful path only).
    std::optional<std::chrono::milliseconds> processExitLatency;
    bool etwSessionLeftOver = false;           // our named session was still listed after stopping (should never happen)
    std::string note;
    bool forced() const { return kind == StopKind::Forced; }
};

struct PresentMonStats {
    IngestStats ingest;
    std::string etwSessionName;
    PresentMonState state = PresentMonState::NotStarted;
    std::optional<std::uint32_t> exitCode;
    bool forcedStop = false;
    std::optional<std::int64_t> shutdownLatencyMs;
    bool startConfirmedByEtw = false;          // the named session was seen running (false when listing is not permitted)
    bool rawRetentionFailed = false;
    std::string stderrTail;
};
void to_json(nlohmann::json& j, const PresentMonStats& s);

class PresentMonSession {
public:
    explicit PresentMonSession(PresentMonConfig config);
    // A session that is still running is stopped (forced) and the reader joined.
    ~PresentMonSession();
    PresentMonSession(const PresentMonSession&) = delete;
    PresentMonSession& operator=(const PresentMonSession&) = delete;

    // Errors: invalid_argument (no sink, bad config), unsupported/integrity_error (binary not verified), whatever
    // beforeStart returned, session_conflict (our session name already running), rights_denied / provider_failure /
    // invalid_argument (PresentMon exited during the startup grace; stderr text decides, see mapPresentMonExit).
    Status start();

    // Stops capture. Graceful: ControlTraceW(STOP) on our own session, wait for PresentMon to drain and exit 0, keep reading
    // until end of stream. If it has not exited after gracefulStopTimeout (or `forced` is requested) the owned helper is
    // terminated, then our named session is stopped, and the result is marked Forced (rows in flight are lost).
    // Idempotent: a second call returns the first result.
    Result<StopResult> stop(bool forced = false);

    PresentMonState state() const;
    // The failure that ended the provider on its own (exit code mapped to an error), if any.
    std::optional<Error> failure() const;
    const std::string& sessionName() const { return sessionName_; }
    std::uint32_t providerPid() const;          // 0 before start

    PresentMonStats stats() const;
    StreamRegistry& streams() { return registry_; }
    const StreamRegistry& streams() const { return registry_; }

private:
    void readerLoop();
    void onReaderFinished();
    void emit(const char* kind, nlohmann::json detail);
    void checkAmbiguity(bool force = false);

    PresentMonConfig config_;
    std::string sessionName_;
    StreamRegistry registry_;
    std::unique_ptr<OwnedProcess> process_;
    std::unique_ptr<PresentMonCsvIngest> ingest_;
    std::thread reader_;
    std::ofstream raw_;

    std::mutex stopMutex_;                     // serializes stop() callers
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    PresentMonState state_ = PresentMonState::NotStarted;
    bool readerDone_ = false;
    std::optional<Error> failure_;
    std::optional<std::uint32_t> exitCode_;
    std::optional<StopResult> stopResult_;
    bool forcedStop_ = false;
    bool startConfirmedByEtw_ = false;
    bool rawFailed_ = false;
    std::string finalStderr_;
    std::atomic<bool> abortRequested_{false};
    std::chrono::steady_clock::time_point lastAmbiguityCheck_{};
    std::vector<std::string> lastAmbiguousCandidates_;
};

}  // namespace ludoris::capture::presentmon
