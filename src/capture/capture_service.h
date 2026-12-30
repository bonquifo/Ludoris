#pragma once
// B3.8: CaptureService, the orchestrator of one capture at a time. One orchestrator thread owns every state
// transition; commands (stop, discard, attach, suspend, shutdown) arrive through a queue. The service never launches,
// pauses, kills or otherwise touches the target process.
#include "../domain/dto/hardware.h"
#include "../storage/profile_service.h"
#include "capture_spool.h"
#include "capture_state.h"
#include "live_rate.h"
#include "process_watcher.h"
#include "providers.h"
#include "session_finalizer.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace ludoris::capture {

struct PreflightItem {
    std::string id;
    std::string title;
    std::string status;          // ok | limited | blocked | info
    std::string detail;
    std::string disabledReason;  // non-empty exactly when status == blocked
};
struct PreflightReport {
    std::vector<PreflightItem> items;
    bool canStart = true;
    std::string summary;
};
void to_json(nlohmann::json& j, const PreflightItem& i);
void to_json(nlohmann::json& j, const PreflightReport& r);

struct CapabilityInfo {
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
    std::string remediation;
};

// What may be done with the running game, decided when it is found and before any sensor starts.
struct LaunchVerdict {
    std::string threadSkipReason;                        // non-empty: the game's threads are not opened
    bool readout = true;                                 // false: no window is drawn over the game
    nlohmann::json running = nlohmann::json::array();    // names of anti-cheat programs running now
};

struct CaptureDeps {
    storage::Store* store = nullptr;
    std::function<std::unique_ptr<IProcessSystem>()> makeProcessSystem = [] { return makeSystemProcessApi(); };
    // The required frame-timing provider (PresentMon adapter) and optional auxiliary providers (sensors, detailed trace).
    std::function<Result<std::unique_ptr<ICaptureProvider>>(const CaptureRequest&)> makeFrameProvider;
    std::function<std::vector<std::unique_ptr<ICaptureProvider>>(const CaptureRequest&)> makeAuxProviders;
    std::function<std::map<std::string, CapabilityInfo>()> probeCapabilities;
    std::function<Result<GpuInfo>(const std::string& adapterKey)> resolveAdapter;
    // (selected adapter key, saved game executable path when known)
    std::function<Result<HardwareSnapshot>(const std::string&, const std::optional<std::string>&)> takeSnapshot;
    std::function<std::optional<std::int64_t>(const std::filesystem::path&)> freeBytes;   // default: GetDiskFreeSpaceEx
    // Read-only settings snapshots for the game's program file, taken when recording starts. Optional.
    std::function<std::vector<std::pair<std::string, nlohmann::json>>(const std::filesystem::path&)> settingsSnapshot;
    // (game, process id of the recorded program). Optional.
    std::function<LaunchVerdict(const GameId&, std::uint32_t)> launchCheck;
    // After a recording that ended because the game closed: what its engine log says, read once (program file, start and
    // end of the recording in unix microseconds). Optional.
    std::function<std::optional<nlohmann::json>(const std::filesystem::path&, std::int64_t, std::int64_t)> engineLog;
    std::int64_t headroomBytes = 512LL * 1024 * 1024;
    int scanIntervalMs = 500;
    int statusIntervalMs = 250;      // status snapshots are emitted at most 4 Hz
};

struct CaptureOutcome {
    SessionId session;
    CaptureState state = CaptureState::Idle;
    StopReason stopReason = StopReason::None;
    std::string completeness = "unknown";
    std::optional<FinalizeReport> finalize;
    std::optional<Error> error;
    nlohmann::json cleanup = nlohmann::json::object();   // handles, sessions and files released; forced stops
    std::string adapterAttribution = "pending";
};
void to_json(nlohmann::json& j, const CaptureOutcome& o);

class CaptureService {
public:
    explicit CaptureService(CaptureDeps deps);
    ~CaptureService();
    CaptureService(const CaptureService&) = delete;
    CaptureService& operator=(const CaptureService&) = delete;

    // Read-only checks; never starts, launches or changes anything. Safe at any time.
    PreflightReport preflight(const CaptureRequest& request);

    // Preflight, hardware snapshot, session row and staging directory; then waits for the target (Armed).
    // Returns once Armed. Errors: the first blocked preflight item, or invalid_state while another capture is active.
    Result<SessionId> arm(const CaptureRequest& request);

    // Commands (asynchronous; the orchestrator performs them).
    Status stop(StopReason reason = StopReason::UserStop);
    Status discard();
    Status attach(std::uint32_t pid);           // choose among ambiguous processes, or attach to an existing one
    // Orderly stop from outside (console Ctrl+C, window close): same as stop(AppExit).
    void requestAppExit();

    CaptureStatus status() const;
    std::vector<ProcessIdentity> ambiguousCandidates() const;
    void setStatusListener(std::function<void(const CaptureStatus&)> listener);

    // Blocks until the capture reaches a terminal state, then returns its outcome and returns the service to Idle.
    // `onTick` (optional) is called every ~100 ms while waiting, e.g. to poll a stop token.
    Result<CaptureOutcome> wait(const std::function<void()>& onTick = {});

private:
    struct Command {
        enum class Kind { Stop, Discard, Attach } kind = Kind::Stop;
        StopReason reason = StopReason::UserStop;
        std::uint32_t pid = 0;
    };

    void run(CaptureRequest request, SessionId id, WatchTarget target);
    void readGameLog(const SessionId& id, UtcMicros ended);
    bool armedPhase(const CaptureRequest& request, ProcessWatcher& watcher, std::optional<BoundProcess>& bound, StopReason& endReason);
    void recordingPhase(const CaptureRequest& request, const SessionId& id, BoundProcess& bound, StopReason& reason);
    void post(Command c);
    bool popCommand(Command& out);
    void emitStatus(bool force);
    void setState(CaptureState s);
    void updateStatus(const std::function<void(CaptureStatus&)>& fn);
    Status persistState(const SessionId& id, CaptureState state, StopReason reason);

    CaptureDeps deps_;
    CaptureStateMachine machine_;
    std::thread thread_;

    mutable std::mutex m_;
    CaptureStatus status_;
    std::vector<ProcessIdentity> ambiguous_;
    std::function<void(const CaptureStatus&)> listener_;
    std::chrono::steady_clock::time_point lastEmit_{};
    std::deque<Command> commands_;
    HANDLE commandEvent_ = nullptr;
    std::optional<CaptureOutcome> outcome_;
    std::condition_variable doneCv_;
    bool running_ = false;
    std::atomic<bool> appExit_{false};

    // Per-capture state used only by the orchestrator thread.
    std::unique_ptr<CaptureSpool> spool_;
    LiveRate liveRate_;
    std::unique_ptr<MeteredSink> meteredSink_;
    std::unique_ptr<ICaptureProvider> frameProvider_;
    std::vector<std::unique_ptr<ICaptureProvider>> auxProviders_;
    nlohmann::json cleanup_ = nlohmann::json::object();
    nlohmann::json providerVersions_ = nlohmann::json::object();
    nlohmann::json attributionEvidence_ = nlohmann::json::object();
    std::optional<SessionClock> clock_;
    std::atomic<int> failureReason_{static_cast<int>(StopReason::None)};
    std::optional<Error> failureError_;
    std::mutex failureMutex_;
    CaptureRequest request_;
    std::filesystem::path executable_;
    std::optional<GpuInfo> adapter_;
    std::optional<SnapshotId> snapshotId_;
    std::optional<ProcessIdentity> boundIdentity_;
    std::int64_t startUtc_ = 0;
};

}  // namespace ludoris::capture
