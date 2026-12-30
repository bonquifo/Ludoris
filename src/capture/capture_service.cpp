#include "capture_service.h"

#include "../platform/file_identity.h"
#include "../platform/log.h"
#include "../platform/qpc.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"

#include <windows.h>
#include <powrprof.h>

#include <algorithm>

namespace ludoris::capture {

using namespace storage;

void to_json(nlohmann::json& j, const PreflightItem& i) {
    j = nlohmann::json{{"id", i.id}, {"title", i.title}, {"status", i.status}, {"detail", i.detail}, {"disabledReason", i.disabledReason}};
}
void to_json(nlohmann::json& j, const PreflightReport& r) {
    j = nlohmann::json{{"items", r.items}, {"canStart", r.canStart}, {"summary", r.summary}};
}
void to_json(nlohmann::json& j, const CaptureOutcome& o) {
    j = nlohmann::json{{"sessionId", o.session},
                       {"state", o.state},
                       {"stopReason", o.stopReason},
                       {"completeness", o.completeness},
                       {"adapterAttribution", o.adapterAttribution},
                       {"cleanup", o.cleanup}};
    if (o.finalize)
        j["finalize"] = {{"streams", o.finalize->streams}, {"frames", o.finalize->frames}, {"sensorSamples", o.finalize->sensorSamples},
                         {"events", o.finalize->events}, {"stagingRemoved", o.finalize->stagingRemoved},
                         {"rawRetained", o.finalize->rawRetained}};
    if (o.error) j["error"] = *o.error;
}

namespace {

std::optional<std::int64_t> defaultFreeBytes(const std::filesystem::path& dir) {
    ULARGE_INTEGER avail{};
    if (!GetDiskFreeSpaceExW(dir.c_str(), &avail, nullptr, nullptr)) return std::nullopt;
    return static_cast<std::int64_t>(avail.QuadPart);
}

PreflightItem item(std::string id, std::string title, std::string status, std::string detail, std::string disabled = {}) {
    return PreflightItem{std::move(id), std::move(title), std::move(status), std::move(detail), std::move(disabled)};
}

std::string capabilityDetail(const CapabilityInfo& c) { return c.reason.empty() ? std::string(toString(c.status)) : c.reason; }

struct PowerCtx {
    std::function<void()> onSuspend;
};
ULONG CALLBACK onPowerEvent(PVOID context, ULONG type, PVOID) {
    if (type == PBT_APMSUSPEND) static_cast<PowerCtx*>(context)->onSuspend();
    return 0;
}

bool isLossStop(StopReason r) {
    return r != StopReason::UserStop && r != StopReason::TargetExit && r != StopReason::RecordLimit && r != StopReason::None;
}

StopReason reasonFromError(const Error& e) {
    if (e.code == ErrorCode::RightsDenied || e.code == ErrorCode::Denied) return StopReason::RightsDenied;
    return StopReason::ProviderFailure;
}

}  // namespace

CaptureService::CaptureService(CaptureDeps deps) : deps_(std::move(deps)) {
    if (!deps_.freeBytes) deps_.freeBytes = defaultFreeBytes;
    commandEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

CaptureService::~CaptureService() {
    if (thread_.joinable()) {
        // An abandoned capture is stopped in an orderly way; its data is finalized.
        post({Command::Kind::Stop, StopReason::AppExit, 0});
        thread_.join();
    }
    if (commandEvent_) CloseHandle(commandEvent_);
}

// ---------------------------------------------------------------------------------------------- preflight
PreflightReport CaptureService::preflight(const CaptureRequest& req) {
    PreflightReport r;
    auto add = [&](PreflightItem i) {
        if (i.status == "blocked") r.canStart = false;
        r.items.push_back(std::move(i));
    };

    // The program file selected for the game, and whether it is still the inspected build.
    GameProfile profile;
    bool haveProfile = false;
    std::optional<GameBuild> latest;
    if (deps_.store) {
        auto g = deps_.store->lock();
        if (auto row = games::get(g.db(), req.gameId)) {
            profile = row.value().profile;
            haveProfile = true;
            if (auto b = builds::latestForGame(g.db(), req.gameId); b) latest = b.value();
        }
    }
    if (!haveProfile) {
        add(item("profile.file", "Program file", "blocked", "The game is not in the library.", "This game is not in your library."));
    } else if (!profile.selectedPath || !profile.selectedFileId) {
        add(item("profile.file", "Program file", "blocked", "No program path is saved for this game.",
                 "Ludoris needs the game's program file to recognise the right process. Re-add the game and allow saving its path."));
    } else {
        auto v = ProfileService(*deps_.store).validate(req.gameId);
        if (!v) add(item("profile.file", "Program file", "blocked", v.error().userMessage, v.error().userMessage));
        else if (v.value().status == FileCheck::Available) add(item("profile.file", "Program file", "ok", v.value().detail));
        else add(item("profile.file", "Program file", "blocked", v.value().detail,
                      v.value().status == FileCheck::Changed ? "The program file changed since it was inspected. Inspect the game again." : v.value().detail));
    }
    add(item("build.inspected", "Inspected build", latest ? "ok" : "limited",
             latest ? "The program file has been inspected." : "No inspection exists yet; the session will not be tied to a build."));

    // Adapter.
    if (!deps_.resolveAdapter) {
        add(item("adapter.selected", "NVIDIA graphics adapter", "blocked", "No adapter resolver is configured.", "Hardware inventory is unavailable."));
    } else if (req.adapterId.empty()) {
        add(item("adapter.selected", "NVIDIA graphics adapter", "blocked", "No adapter was selected.", "Choose the NVIDIA graphics card to monitor."));
    } else if (auto a = deps_.resolveAdapter(req.adapterId); !a) {
        add(item("adapter.selected", "NVIDIA graphics adapter", "blocked", a.error().userMessage, "The selected graphics adapter is not present."));
    } else if (!a.value().isNvidia) {
        add(item("adapter.selected", "NVIDIA graphics adapter", "blocked", "The selected adapter is not an NVIDIA card.", "Ludoris profiles NVIDIA graphics cards."));
    } else {
        add(item("adapter.selected", "NVIDIA graphics adapter", "ok", a.value().name + " (" + a.value().adapterKey + ")"));
    }

    // Capabilities.
    std::map<std::string, CapabilityInfo> caps;
    if (deps_.probeCapabilities) caps = deps_.probeCapabilities();
    auto capItem = [&](const char* id, const char* title, bool required, const char* limitedNote) {
        auto it = caps.find(id);
        if (it == caps.end()) {
            add(item(id, title, required ? "blocked" : "limited", "Not probed.", required ? "This capability has not been probed." : ""));
            return;
        }
        if (it->second.status == MetricStatus::Ok) { add(item(id, title, "ok", capabilityDetail(it->second))); return; }
        if (required) add(item(id, title, "blocked", capabilityDetail(it->second), capabilityDetail(it->second) + (it->second.remediation.empty() ? "" : " " + it->second.remediation)));
        else add(item(id, title, "limited", capabilityDetail(it->second) + " " + limitedNote));
    };
    capItem("frames.presentmon", "Frame timing capture", true, "");
    capItem("etw.realtime_rights", "Real-time tracing rights", true, "");
    capItem("nvml.loaded", "NVIDIA Management Library", false, "GPU sensors will be limited.");
    if (req.scopes.detailedTrace) {
        if (!req.scopes.acceptedSystemTraceDisclosure)
            add(item("detailed.disclosure", "Detailed trace disclosure", "blocked", "The system-wide trace disclosure has not been accepted.",
                     "A detailed trace listens system-wide and filters in memory to the game; accept the disclosure to continue."));
        else
            add(item("detailed.disclosure", "Detailed trace disclosure", "ok", "Accepted."));
    }

    // Disk and limits.
    if (deps_.store) {
        const auto free = deps_.freeBytes(deps_.store->root().dir(Dir::SessionsStaging));
        const std::int64_t need = req.maxSpoolBytes + deps_.headroomBytes;
        if (!free) add(item("disk.headroom", "Disk space", "limited", "Free space could not be determined."));
        else if (*free < need) add(item("disk.headroom", "Disk space", "blocked", "Not enough free space for a capture.",
                                        "Free at least " + std::to_string(need / (1024 * 1024)) + " MiB on the drive that holds Ludoris data."));
        else add(item("disk.headroom", "Disk space", "ok", std::to_string(*free / (1024 * 1024)) + " MiB free."));
    }
    std::string limitProblem;
    if (req.armTimeoutSeconds < 5 || req.armTimeoutSeconds > 3600) limitProblem = "Waiting time must be 5 s to 60 min.";
    else if (req.recordLimitSeconds != 0 && (req.recordLimitSeconds < 5 || req.recordLimitSeconds > 7200))
        limitProblem = "Recording limit must be 5 s to 2 h, or 0 for none.";
    else if (req.maxSpoolBytes < 8LL * 1024 * 1024 || req.maxSpoolBytes > 4LL * 1024 * 1024 * 1024) limitProblem = "Spool size must be 8 MiB to 4 GiB.";
    else if (req.sampleIntervalMs < 250 || req.sampleIntervalMs > 10000) limitProblem = "Sensor interval must be 250 ms to 10 s.";
    else if (!req.scopes.frameTiming) limitProblem = "Frame timing is required for a baseline capture.";
    add(item("limits", "Limits", limitProblem.empty() ? "ok" : "blocked", limitProblem.empty() ? "Within supported limits." : limitProblem, limitProblem));

    const auto st = machine_.state();
    const bool idle = st == CaptureState::Idle || st == CaptureState::Preflight || isTerminal(st);
    add(item("capture.idle", "No other capture", idle ? "ok" : "blocked", idle ? "No capture is active." : "A capture is already in progress.",
             idle ? "" : "Another capture is active; stop or discard it first."));

    r.summary = r.canStart ? "Ready to arm." : "Not ready: see the blocked items.";
    return r;
}

// ---------------------------------------------------------------------------------------------- status
void CaptureService::updateStatus(const std::function<void(CaptureStatus&)>& fn) {
    std::lock_guard lock(m_);
    fn(status_);
}

void CaptureService::setState(CaptureState s) {
    (void)machine_.transition(s);
    updateStatus([&](CaptureStatus& st) { st.state = s; });
    emitStatus(true);
}

void CaptureService::emitStatus(bool force) {
    CaptureStatus copy;
    std::function<void(const CaptureStatus&)> fn;
    {
        std::lock_guard lock(m_);
        const auto now = std::chrono::steady_clock::now();
        if (!force && now - lastEmit_ < std::chrono::milliseconds(deps_.statusIntervalMs)) return;
        lastEmit_ = now;
        copy = status_;
        fn = listener_;
    }
    if (clock_ && copy.state == CaptureState::Recording) {
        if (auto e = clock_->nowElapsed()) copy.elapsed = e.value();
    }
    if (spool_) {
        const auto c = spool_->counters();
        copy.framesReceived = c.frames();
        copy.framesDropped = c.framesDropped();
    }
    if (copy.state == CaptureState::Recording) {
        if (const auto live = liveRate_.read()) {
            copy.liveFps = live->fps;
            copy.liveFrameMs = live->frameMs;
            copy.liveShownFps = live->shownFps;
        }
    }
    if (fn) fn(copy);
}

void CaptureService::setStatusListener(std::function<void(const CaptureStatus&)> listener) {
    std::lock_guard lock(m_);
    listener_ = std::move(listener);
}

CaptureStatus CaptureService::status() const {
    std::lock_guard lock(m_);
    CaptureStatus s = status_;
    s.state = machine_.state();
    return s;
}

std::vector<ProcessIdentity> CaptureService::ambiguousCandidates() const {
    std::lock_guard lock(m_);
    return ambiguous_;
}

Status CaptureService::persistState(const SessionId& id, CaptureState state, StopReason reason) {
    auto g = deps_.store->lock();
    return sessions::setState(g.db(), id, state, reason, std::nullopt, UtcMicros{utcNowMicros()});
}

// ---------------------------------------------------------------------------------------------- arm
Result<SessionId> CaptureService::arm(const CaptureRequest& request) {
    if (!deps_.store || !deps_.makeFrameProvider)
        return makeError(ErrorCode::Internal, Subsystem::Capture, "Capture is not configured.", "missing store or frame provider factory");
    {
        std::lock_guard lock(m_);
        if (running_) return makeError(ErrorCode::InvalidState, Subsystem::Capture, "A capture is already in progress.");
    }
    if (thread_.joinable()) thread_.join();
    if (machine_.state() != CaptureState::Idle) {
        if (auto s = machine_.reset(); !s) return s.error();
    }
    LUDORIS_CHECK(machine_.transition(CaptureState::Preflight));

    auto fail = [&](Error e) -> Result<SessionId> {
        (void)machine_.transition(CaptureState::Failed);
        (void)machine_.reset();
        updateStatus([](CaptureStatus& st) { st = CaptureStatus{}; });
        return e;
    };

    const auto report = preflight(request);
    for (const auto& i : report.items) {
        if (i.status == "blocked")
            return fail(makeError(ErrorCode::ValidationFailed, Subsystem::Capture, "Capture cannot start: " + i.title + ".", i.detail, false, i.disabledReason));
    }

    // Everything below is Ludoris-owned state: a hardware snapshot, the session row and its staging directory.
    GameProfile profile;
    {
        auto g = deps_.store->lock();
        auto row = games::get(g.db(), request.gameId);
        if (!row) return fail(row.error());
        profile = row.value().profile;
    }
    std::optional<GpuInfo> adapter;
    if (deps_.resolveAdapter) {
        auto a = deps_.resolveAdapter(request.adapterId);
        if (a) adapter = a.value();
    }
    std::optional<SnapshotId> snapshotId;
    if (deps_.takeSnapshot) {
        auto snap = deps_.takeSnapshot(request.adapterId, profile.selectedPath);
        if (snap) {
            auto g = deps_.store->lock();
            if (auto s = snapshots::insert(g.db(), snap.value()); s) snapshotId = snap.value().id;
        }
    }

    SessionRow row;
    row.id = newId<SessionTag>();
    row.gameId = request.gameId;
    if (request.buildId.isNil()) {
        auto g = deps_.store->lock();
        if (auto b = builds::latestForGame(g.db(), request.gameId); b && b.value()) row.buildId = b.value()->id;
    } else {
        row.buildId = request.buildId;
    }
    row.snapshotId = snapshotId;
    row.kind = request.kind;
    row.state = CaptureState::Preflight;
    row.adapterKey = request.adapterId;
    row.conditions = request.conditions;
    row.captureProfile = {{"sampleIntervalMs", request.sampleIntervalMs}, {"armTimeoutSeconds", request.armTimeoutSeconds},
                          {"recordLimitSeconds", request.recordLimitSeconds}, {"maxSpoolBytes", request.maxSpoolBytes},
                          {"retainRaw", request.retainRaw}, {"scopes", request.scopes}};
    {
        FILETIME c, e, k, u;
        if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) {
            row.ownerPid = static_cast<std::int64_t>(GetCurrentProcessId());
            row.ownerCreationFiletime = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
        }
    }
    row.createdUtc = row.updatedUtc = UtcMicros{utcNowMicros()};
    {
        auto g = deps_.store->lock();
        if (auto s = sessions::insert(g.db(), row); !s) return fail(s.error());
    }
    auto stagingDir = deps_.store->root().resolve(deps_.store->root().dir(Dir::SessionsStaging) / std::filesystem::path(row.id.toString()));
    if (!stagingDir || !deps_.store->root().ensureDirectory(stagingDir.value())) {
        (void)discardSession(*deps_.store, row.id, CaptureState::Failed, StopReason::None);
        return fail(makeError(ErrorCode::IoError, Subsystem::Capture, "The capture's staging folder could not be created."));
    }

    {
        std::lock_guard lock(m_);
        status_ = CaptureStatus{};
        status_.sessionId = row.id;
        status_.adapterAttribution = "pending";
        if (deps_.probeCapabilities)
            for (auto& [k, v] : deps_.probeCapabilities()) status_.capabilityStatuses[k] = v.status;
        outcome_.reset();
        ambiguous_.clear();
        commands_.clear();
        running_ = true;
    }
    request_ = request;
    executable_ = profile.selectedPath ? pathFromUtf8(*profile.selectedPath) : std::filesystem::path();
    adapter_ = adapter;
    snapshotId_ = snapshotId;
    cleanup_ = nlohmann::json::object();
    providerVersions_ = nlohmann::json::object();
    attributionEvidence_ = nlohmann::json::object();
    clock_.reset();
    failureReason_ = static_cast<int>(StopReason::None);
    failureError_.reset();
    boundIdentity_.reset();
    appExit_ = false;

    LUDORIS_CHECK(machine_.transition(CaptureState::Armed));
    updateStatus([](CaptureStatus& st) { st.state = CaptureState::Armed; });
    (void)persistState(row.id, CaptureState::Armed, StopReason::None);
    emitStatus(true);

    WatchTarget target{pathToUtf8(pathFromUtf8(*profile.selectedPath).filename()), *profile.selectedFileId};
    SessionId id = row.id;
    thread_ = std::thread([this, request, id, target] { run(request, id, target); });
    return id;
}

// ---------------------------------------------------------------------------------------------- commands
void CaptureService::post(Command c) {
    {
        std::lock_guard lock(m_);
        commands_.push_back(c);
    }
    SetEvent(commandEvent_);
}

bool CaptureService::popCommand(Command& out) {
    std::lock_guard lock(m_);
    if (commands_.empty()) return false;
    out = commands_.front();
    commands_.pop_front();
    return true;
}

Status CaptureService::stop(StopReason reason) {
    const auto s = machine_.state();
    if (s != CaptureState::Armed && s != CaptureState::Recording)
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "There is no capture to stop.", std::string(toString(s)));
    post({Command::Kind::Stop, reason, 0});
    return Ok();
}
Status CaptureService::discard() {
    const auto s = machine_.state();
    if (s != CaptureState::Armed && s != CaptureState::Recording)
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "There is no capture to discard.", std::string(toString(s)));
    post({Command::Kind::Discard, StopReason::UserDiscard, 0});
    return Ok();
}
Status CaptureService::attach(std::uint32_t pid) {
    if (machine_.state() != CaptureState::Armed)
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "A process can be chosen only while waiting for the game.");
    post({Command::Kind::Attach, StopReason::None, pid});
    return Ok();
}
void CaptureService::requestAppExit() {
    appExit_ = true;
    const auto s = machine_.state();
    if (s == CaptureState::Armed || s == CaptureState::Recording) post({Command::Kind::Stop, StopReason::AppExit, 0});
}

// ---------------------------------------------------------------------------------------------- orchestrator
void CaptureService::run(CaptureRequest request, SessionId id, WatchTarget target) {
    CaptureOutcome out;
    out.session = id;
    StopReason reason = StopReason::None;
    std::optional<BoundProcess> bound;

    ProcessWatcher watcher(target, deps_.makeProcessSystem());
    if (request.attachPid) {
        auto b = watcher.attach(*request.attachPid);
        if (b) bound = std::move(b.value());
        else out.error = b.error();
    }

    bool proceed = !out.error;
    if (!bound && proceed) proceed = armedPhase(request, watcher, bound, reason);

    if (proceed && bound) {
        boundIdentity_ = bound->identity;
        updateStatus([&](CaptureStatus& st) { st.process = bound->identity; });
        recordingPhase(request, id, *bound, reason);
    } else {
        // Armed ended without a process: canceled (timeout / user) or failed (explicit attach refused).
        const CaptureState end = out.error ? CaptureState::Failed : CaptureState::Canceled;
        (void)machine_.transition(end);
        updateStatus([&](CaptureStatus& st) { st.state = end; st.stopReason = reason; });
        (void)discardSession(*deps_.store, id, end, reason);
    }

    // Collect the outcome.
    {
        auto g = deps_.store->lock();
        if (auto row = sessions::get(g.db(), id)) {
            out.stopReason = row.value().stopReason;
            out.completeness = row.value().completeness;
        }
    }
    out.state = machine_.state();
    out.cleanup = cleanup_;
    {
        std::lock_guard lock(m_);
        out.adapterAttribution = status_.adapterAttribution;
        if (!out.error && failureError_) out.error = failureError_;
        if (cleanup_.contains("finalize")) {
            FinalizeReport f;
            f.frames = cleanup_["finalize"].value("frames", std::int64_t{0});
            f.sensorSamples = cleanup_["finalize"].value("sensorSamples", std::int64_t{0});
            f.events = cleanup_["finalize"].value("events", std::int64_t{0});
            f.streams = cleanup_["finalize"].value("streams", std::int64_t{0});
            f.stagingRemoved = cleanup_["finalize"].value("stagingRemoved", false);
            f.rawRetained = cleanup_["finalize"].value("rawRetained", false);
            f.completeness = out.completeness;
            out.finalize = f;
        }
        status_.state = out.state;
        status_.stopReason = out.stopReason;
        outcome_ = out;
        running_ = false;
    }
    emitStatus(true);
    doneCv_.notify_all();
}

bool CaptureService::armedPhase(const CaptureRequest& request, ProcessWatcher& watcher, std::optional<BoundProcess>& bound, StopReason& endReason) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(request.armTimeoutSeconds);
    auto nextScan = std::chrono::steady_clock::now();
    for (;;) {
        Command cmd;
        while (popCommand(cmd)) {
            if (cmd.kind == Command::Kind::Stop) { endReason = cmd.reason == StopReason::UserStop ? StopReason::UserDiscard : cmd.reason; return false; }
            if (cmd.kind == Command::Kind::Discard) { endReason = StopReason::UserDiscard; return false; }
            if (cmd.kind == Command::Kind::Attach) {
                auto b = watcher.attach(cmd.pid);
                if (b) { bound = std::move(b.value()); return true; }
                std::lock_guard lock(failureMutex_);
                failureError_ = b.error();   // reported with the outcome; the capture keeps waiting
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) { endReason = StopReason::ArmTimeout; return false; }
        if (now >= nextScan) {
            auto scan = watcher.scanOnce();
            if (scan.outcome == ScanOutcome::Bound && scan.bound) { bound = std::move(scan.bound); return true; }
            {
                std::lock_guard lock(m_);
                ambiguous_ = scan.outcome == ScanOutcome::Ambiguous ? scan.candidates : std::vector<ProcessIdentity>{};
            }
            nextScan = now + std::chrono::milliseconds(deps_.scanIntervalMs);
        }
        emitStatus(false);
        WaitForSingleObject(commandEvent_, 50);
    }
}

void CaptureService::recordingPhase(const CaptureRequest& armed, const SessionId& id, BoundProcess& bound, StopReason& reason) {
    // The launch check runs here, before any provider or sensor touches the game.
    CaptureRequest request = armed;
    LaunchVerdict verdict;
    if (deps_.launchCheck) verdict = deps_.launchCheck(request.gameId, bound.identity.pid);
    if (request.threadSkipReason.empty()) request.threadSkipReason = verdict.threadSkipReason;
    if (!verdict.readout) request.scopes.overlay = false;
    (void)machine_.transition(CaptureState::Recording);
    updateStatus([&](CaptureStatus& st) {
        st.state = CaptureState::Recording;
        st.readout = verdict.readout;
    });
    clock_ = SessionClock::start();
    startUtc_ = clock_->metadata().originUtcMicros;
    // The row learns the target and the clock the moment recording begins.
    {
        auto g = deps_.store->lock();
        if (auto row = sessions::get(g.db(), id)) {
            SessionRow s = row.value();
            s.state = CaptureState::Recording;
            s.startUtc = UtcMicros{startUtc_};
            s.targetPid = bound.identity.pid;
            s.targetCreationFiletime = bound.identity.creationFiletime;
            s.clock = clock_->metadata();
            s.updatedUtc = UtcMicros{utcNowMicros()};
            (void)sessions::update(g.db(), s);
        }
    }
    emitStatus(true);

    const auto stagingDir = deps_.store->root().dir(Dir::SessionsStaging) / std::filesystem::path(id.toString());
    SpoolOptions so;
    so.maxBytes = request.maxSpoolBytes;
    auto faultFn = [this](SpoolFault f, const Error& e) {
        const StopReason r = f == SpoolFault::StorageLimit ? StopReason::StorageLimit : f == SpoolFault::DiskFull ? StopReason::DiskFull : StopReason::ProviderFailure;
        {
            std::lock_guard lock(failureMutex_);
            if (failureReason_ == static_cast<int>(StopReason::None)) { failureReason_ = static_cast<int>(r); failureError_ = e; }
        }
        post({Command::Kind::Stop, r, 0});
    };

    auto abortStart = [&](StopReason why, const Error& error) {
        for (auto& p : auxProviders_) if (p) (void)p->stop();
        if (frameProvider_) (void)frameProvider_->stop();
        if (spool_) (void)spool_->close();
        spool_.reset();
        auxProviders_.clear();
        frameProvider_.reset();
        reason = why;
        {
            std::lock_guard lock(failureMutex_);
            failureError_ = error;
        }
        (void)machine_.transition(CaptureState::Failed);
        updateStatus([&](CaptureStatus& st) { st.state = CaptureState::Failed; st.stopReason = why; });
        (void)discardSession(*deps_.store, id, CaptureState::Failed, why);
    };

    auto spool = CaptureSpool::create(stagingDir, id, so, faultFn);
    if (!spool) { abortStart(StopReason::DiskFull, spool.error()); return; }
    spool_ = std::move(spool.value());

    ProviderContext ctx;
    ctx.session = id;
    ctx.process = bound.identity;
    ctx.processHandle = bound.handle.get();
    ctx.clock = &*clock_;
    liveRate_.reset();
    meteredSink_ = std::make_unique<MeteredSink>(*spool_, liveRate_);
    ctx.sink = meteredSink_.get();
    ctx.adapterKey = request.adapterId;
    ctx.stagingDir = stagingDir;
    ctx.gameExecutable = executable_;
    ctx.retainRaw = request.retainRaw;
    ctx.trackPcLatency = request.trackPcLatency;
    ctx.trackHybridPresent = request.trackHybridPresent;
    ctx.sampleIntervalMs = request.sampleIntervalMs;
    ctx.recordLimitSeconds = request.recordLimitSeconds;
    ctx.onFailure = [this](StopReason r, const Error& e) {
        {
            std::lock_guard lock(failureMutex_);
            if (failureReason_ == static_cast<int>(StopReason::None)) { failureReason_ = static_cast<int>(r); failureError_ = e; }
        }
        post({Command::Kind::Stop, r, 0});
    };
    ctx.onAttribution = [this](const std::string& st, const nlohmann::json& evidence) {
        std::lock_guard lock(m_);
        status_.adapterAttribution = st;
        attributionEvidence_ = evidence;
    };

    if (!verdict.running.empty())
        spool_->onEvent(factEvent("protection.running", ElapsedNs{0}, {{"programs", verdict.running}}));

    auto provider = deps_.makeFrameProvider(request);
    if (!provider) { abortStart(reasonFromError(provider.error()), provider.error()); return; }
    frameProvider_ = std::move(provider.value());
    if (auto s = frameProvider_->start(ctx); !s) { abortStart(reasonFromError(s.error()), s.error()); return; }
    providerVersions_[frameProvider_->name()] = frameProvider_->versions();

    if (deps_.makeAuxProviders) {
        for (auto& p : deps_.makeAuxProviders(request)) {
            if (!p) continue;
            if (auto s = p->start(ctx); s) {
                providerVersions_[p->name()] = p->versions();
                auxProviders_.push_back(std::move(p));
            } else {
                // Optional providers degrade the capture; they never fail it.
                spool_->onEvent({"provider_unavailable", ElapsedNs{0},
                                 {{"provider", p->name()}, {"code", toString(s.error().code)}, {"message", s.error().userMessage}}});
            }
        }
    }

    PowerCtx power{[this] { post({Command::Kind::Stop, StopReason::Suspend, 0}); }};
    HPOWERNOTIFY powerHandle = nullptr;
    DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS sub{onPowerEvent, &power};
    PowerRegisterSuspendResumeNotification(DEVICE_NOTIFY_CALLBACK, &sub, &powerHandle);

    const std::int64_t limitNs = static_cast<std::int64_t>(request.recordLimitSeconds) * kNanosPerSecond;
    HANDLE waits[2] = {commandEvent_, bound.handle.get()};
    for (;;) {
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 100);
        Command cmd;
        bool done = false;
        while (popCommand(cmd)) {
            if (cmd.kind == Command::Kind::Stop) { reason = cmd.reason; done = true; break; }
            if (cmd.kind == Command::Kind::Discard) { reason = StopReason::UserDiscard; done = true; break; }
        }
        if (done) break;
        if (w == WAIT_OBJECT_0 + 1 && request.scopes.stopOnTargetExit) { reason = StopReason::TargetExit; break; }
        if (auto e = clock_->nowElapsed(); e && limitNs > 0 && e.value().value >= limitNs) { reason = StopReason::RecordLimit; break; }
        emitStatus(false);
    }
    if (powerHandle) PowerUnregisterSuspendResumeNotification(powerHandle);
    {
        // A provider failure that raced with a user command wins: it is the more informative reason.
        std::lock_guard lock(failureMutex_);
        if (failureReason_ != static_cast<int>(StopReason::None) && reason != StopReason::UserDiscard) reason = static_cast<StopReason>(failureReason_.load());
    }

    // ---- Stopping: orderly provider stop, join, cleanup report ----
    (void)machine_.transition(CaptureState::Stopping);
    updateStatus([&](CaptureStatus& st) { st.state = CaptureState::Stopping; st.stopReason = reason; });
    (void)persistState(id, CaptureState::Stopping, reason);
    emitStatus(true);

    nlohmann::json providers = nlohmann::json::object();
    nlohmann::json released = nlohmann::json::array();
    bool forced = false;
    std::string stderrTail;
    std::int64_t lost = -1;
    auto stopProvider = [&](ICaptureProvider& p) {
        auto rep = p.stop();
        forced = forced || rep.forced;
        if (!rep.stderrTail.empty()) stderrTail = rep.stderrTail;
        for (auto& r : rep.released) released.push_back(p.name() + ": " + r);
        providers[p.name()] = {{"forced", rep.forced}, {"detail", rep.detail}};
        if (rep.detail.contains("lostPresents") && rep.detail["lostPresents"].is_number_integer())
            lost = std::max<std::int64_t>(lost, 0) + rep.detail["lostPresents"].get<std::int64_t>();
    };
    for (auto& p : auxProviders_) stopProvider(*p);
    if (frameProvider_) stopProvider(*frameProvider_);
    spool_->setManifestExtra({{"stopReason", toString(reason)}, {"stderrTail", stderrTail}});
    const Status closed = spool_->close();
    const SpoolCounters counters = spool_->counters();
    released.push_back("spool writer thread joined");
    cleanup_ = {{"forcedProviderStop", forced}, {"released", released}, {"providers", providers},
                {"spoolBytes", counters.bytes}, {"framesAccepted", counters.framesAccepted},
                {"framesQueueDropped", counters.framesQueueDropped}, {"sensorsQueueDropped", counters.sensorsQueueDropped}};
    auxProviders_.clear();
    frameProvider_.reset();
    spool_.reset();

    if (reason == StopReason::UserDiscard) {
        (void)machine_.transition(CaptureState::Discarded);
        updateStatus([](CaptureStatus& st) { st.state = CaptureState::Discarded; });
        (void)discardSession(*deps_.store, id, CaptureState::Discarded, StopReason::UserDiscard);
        return;
    }

    // ---- Finalizing ----
    (void)machine_.transition(CaptureState::Finalizing);
    updateStatus([](CaptureStatus& st) { st.state = CaptureState::Finalizing; });
    (void)persistState(id, CaptureState::Finalizing, reason);
    emitStatus(true);

    FinalizeSpec spec;
    spec.session = id;
    spec.stopReason = reason;
    spec.endUtc = UtcMicros{utcNowMicros()};
    if (auto e = clock_->nowElapsed()) spec.activeDurationNs = e.value().value;
    spec.framesReceived = counters.frames();   // frames, the unit framesLost is in
    if (lost >= 0) spec.framesLost = lost;
    spec.framesDropped = counters.framesDropped();
    spec.clock = clock_->metadata();
    spec.providerVersions = providerVersions_;
    spec.captureProfile = {{"sampleIntervalMs", request.sampleIntervalMs}, {"recordLimitSeconds", request.recordLimitSeconds},
                           {"maxSpoolBytes", request.maxSpoolBytes}, {"retainRaw", request.retainRaw}, {"scopes", request.scopes},
                           {"cleanup", cleanup_}};
    spec.adapterKey = request.adapterId;
    spec.targetPid = bound.identity.pid;
    spec.targetCreationFiletime = bound.identity.creationFiletime;
    spec.retainRaw = request.retainRaw;
    {
        std::lock_guard lock(m_);
        spec.streamAttribution = {{"status", status_.adapterAttribution}, {"evidence", attributionEvidence_}};
    }
    spec.completeness = isLossStop(reason) || !closed ? "partial" : "complete";
    spec.finalState = counters.framesWritten > 0 ? CaptureState::Completed : CaptureState::Failed;

    auto fin = finalizeSession(*deps_.store, spec);
    if (!fin) {
        {
            std::lock_guard lock(failureMutex_);
            failureError_ = fin.error();
        }
        (void)machine_.transition(CaptureState::Failed);
        updateStatus([](CaptureStatus& st) { st.state = CaptureState::Failed; });
        // The staging directory is intentionally kept; `sessions recover` can finalize it later.
        (void)persistState(id, CaptureState::Interrupted, reason);
        cleanup_["finalizeError"] = fin.error().technicalDetail;
        return;
    }
    cleanup_["finalize"] = {{"frames", fin.value().frames}, {"sensorSamples", fin.value().sensorSamples}, {"events", fin.value().events},
                            {"streams", fin.value().streams}, {"stagingRemoved", fin.value().stagingRemoved}, {"rawRetained", fin.value().rawRetained}};
    if (reason == StopReason::TargetExit && spec.finalState == CaptureState::Completed) readGameLog(id, spec.endUtc);
    (void)machine_.transition(spec.finalState);
    updateStatus([&](CaptureStatus& st) { st.state = machine_.state(); st.stopReason = reason; });
    if (counters.framesWritten == 0) {
        std::lock_guard lock(failureMutex_);
        failureError_ = makeError(ErrorCode::Unavailable, Subsystem::Capture, "No frames were received from the game.",
                                  "The frame provider delivered no rows before the capture ended.", false,
                                  "Make sure the game was presenting frames while recording.");
    }
}

// The game has closed: its engine's log is read once, and only recognized values are kept. A failure leaves the recording
// as it is.
void CaptureService::readGameLog(const SessionId& id, UtcMicros ended) {
    if (!deps_.engineLog || executable_.empty()) return;
    try {
        const auto log = deps_.engineLog(executable_, startUtc_, ended.value);
        if (!log) return;
        auto g = deps_.store->lock();
        (void)facts::append(g.db(), id, "engine_log", *log);
    } catch (const std::exception&) {
        logWarn("capture", "The game's engine log could not be read.");
    }
}

Result<CaptureOutcome> CaptureService::wait(const std::function<void()>& onTick) {
    std::unique_lock lock(m_);
    if (!running_ && !outcome_ && !thread_.joinable())
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "No capture is running.");
    while (!outcome_) {
        doneCv_.wait_for(lock, std::chrono::milliseconds(100));
        if (onTick) {
            lock.unlock();
            onTick();
            lock.lock();
        }
    }
    CaptureOutcome out = *outcome_;
    lock.unlock();
    if (thread_.joinable()) thread_.join();
    (void)machine_.reset();
    return out;
}

}  // namespace ludoris::capture
