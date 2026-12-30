#include "presentmon_session.h"

#include "../../platform/text.h"
#include "etw_control.h"

#include <algorithm>
#include <cctype>

namespace ludoris::capture::presentmon {

namespace {

using Clock = std::chrono::steady_clock;

std::string lowerText(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::chrono::milliseconds since(Clock::time_point t) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t); }

}  // namespace

std::string_view toString(PresentMonState s) {
    switch (s) {
        case PresentMonState::NotStarted: return "not_started";
        case PresentMonState::Running: return "running";
        case PresentMonState::Stopping: return "stopping";
        case PresentMonState::Stopped: return "stopped";
        case PresentMonState::Failed: return "failed";
    }
    return "invalid";
}

std::string_view toString(StopKind k) {
    switch (k) {
        case StopKind::Graceful: return "graceful";
        case StopKind::Forced: return "forced";
        case StopKind::AlreadyEnded: return "already_ended";
        case StopKind::ProviderFailed: return "provider_failed";
    }
    return "invalid";
}

void to_json(nlohmann::json& j, const PresentMonStats& s) {
    j = nlohmann::json{{"ingest", s.ingest},
                       {"etw_session_name", s.etwSessionName},
                       {"state", std::string(toString(s.state))},
                       {"forced_stop", s.forcedStop},
                       {"start_confirmed_by_etw", s.startConfirmedByEtw},
                       {"raw_retention_failed", s.rawRetentionFailed},
                       {"stderr_tail", s.stderrTail}};
    j["exit_code"] = s.exitCode ? nlohmann::json(*s.exitCode) : nlohmann::json(nullptr);
    j["shutdown_latency_ms"] = s.shutdownLatencyMs ? nlohmann::json(*s.shutdownLatencyMs) : nlohmann::json(nullptr);
}

std::string presentMonSessionName(const SessionId& id) { return "Ludoris-PM-" + id.toString(); }

namespace {
constexpr int kUntilClosedSafetySeconds = 24 * 3600;
}

std::vector<std::wstring> buildPresentMonArguments(std::uint32_t pid, const std::string& sessionName, int recordLimitSeconds,
                                                   bool trackPcLatency, bool trackHybridPresent) {
    std::vector<std::wstring> arguments = {L"--process_id",         std::to_wstring(pid),
            L"--output_stdout",      L"--qpc_time",
            L"--no_track_input",     L"--no_console_stats",
            L"--write_display_metadata",
            L"--session_name",       fromUtf8(sessionName),
            L"--timed",              std::to_wstring(recordLimitSeconds > 0 ? recordLimitSeconds + 60 : kUntilClosedSafetySeconds),
            L"--terminate_after_timed"};
    // Both add columns only: a game that sends no PC Latency events gets "NA" in every row.
    if (trackPcLatency) arguments.push_back(L"--track_pc_latency");
    if (trackHybridPresent) arguments.push_back(L"--track_hybrid_present");
    return arguments;
}

std::optional<Error> mapPresentMonExit(std::uint32_t exitCode, const std::string& stderrText) {
    if (exitCode == 0) return std::nullopt;
    const std::string text = lowerText(stderrText);
    const std::string detail = "PresentMon exit code " + std::to_string(exitCode) + (stderrText.empty() ? "" : "; stderr: " + stderrText);
    if (exitCode == 6) {
        if (text.find("already") != std::string::npos || text.find("name collision") != std::string::npos)
            return makeError(ErrorCode::SessionConflict, Subsystem::Capture,
                             "A trace session with this name is already running, so PresentMon could not start.", detail, false,
                             "Stop the leftover Ludoris trace session and try again.");
        if (text.find("access denied") != std::string::npos || text.find("access is denied") != std::string::npos ||
            text.find("administrative privileges") != std::string::npos || text.find("performance log users") != std::string::npos)
            return makeError(ErrorCode::RightsDenied, Subsystem::Capture,
                             "Windows did not allow this account to start the frame-timing trace session.", detail, false,
                             "Run the one-time setup that grants trace access (Performance Log Users), then sign out and in again.");
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "PresentMon could not start its trace session.", detail);
    }
    if (exitCode == 1)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "PresentMon rejected its arguments.", detail);
    if (exitCode == 7)
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "PresentMon could not stop an existing trace session.", detail);
    return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "PresentMon ended unexpectedly.", detail);
}

PresentMonSession::PresentMonSession(PresentMonConfig config)
    : config_(std::move(config)), sessionName_(presentMonSessionName(config_.sessionId)), registry_(config_.clock.metadata().qpcFrequency, config_.streamOptions) {}

PresentMonSession::~PresentMonSession() {
    bool needStop = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        needStop = state_ == PresentMonState::Running || state_ == PresentMonState::Stopping;
    }
    if (needStop) (void)stop(true);
    if (reader_.joinable()) {
        if (process_) (void)process_->killJob();
        reader_.join();
    }
}

void PresentMonSession::emit(const char* kind, nlohmann::json detail) {
    if (!config_.sink) return;
    const auto at = config_.clock.nowElapsed();
    config_.sink->onEvent(CaptureEvent{kind, at ? at.value() : ElapsedNs{}, std::move(detail)});
}

PresentMonState PresentMonSession::state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

std::optional<Error> PresentMonSession::failure() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return failure_;
}

std::uint32_t PresentMonSession::providerPid() const { return process_ ? process_->pid() : 0; }

Status PresentMonSession::start() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ != PresentMonState::NotStarted)
            return makeError(ErrorCode::InvalidState, Subsystem::Capture, "This PresentMon session was already started.");
    }
    if (!config_.sink) return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "A PresentMon session needs a capture sink.");
    if (config_.target.pid == 0) return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "A PresentMon session needs a target process id.");
    if (!config_.binaryPath.is_absolute())
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "The PresentMon binary path must be a full path.", pathToUtf8(config_.binaryPath));

    if (config_.verifyBinary) LUDORIS_CHECK(config_.verifyBinary());
    // Recorded BEFORE anything is launched, so a crash right after the launch still leaves the name on record for recovery.
    if (config_.beforeStart) LUDORIS_CHECK(config_.beforeStart(sessionName_));

    if (auto existing = etwSessionExists(sessionName_); existing && existing.value())
        return makeError(ErrorCode::SessionConflict, Subsystem::Capture, "A trace session with this name is already running.", sessionName_);

    if (!config_.rawCsvPath.empty()) {
        raw_.open(config_.rawCsvPath, std::ios::binary | std::ios::trunc);
        if (!raw_) return makeError(ErrorCode::IoError, Subsystem::Capture, "The raw PresentMon file could not be created.", pathToUtf8(config_.rawCsvPath));
    }

    OwnedProcessOptions options;
    options.executable = config_.binaryPath;
    options.arguments = config_.argumentsOverride ? *config_.argumentsOverride
                                                  : buildPresentMonArguments(config_.target.pid, sessionName_, config_.recordLimitSeconds,
                                                                                 config_.trackPcLatency, config_.trackHybridPresent);
    auto started = OwnedProcess::start(options);
    if (!started) return started.error();
    process_ = std::move(started).value();

    NormalizerConfig nc;
    nc.session = config_.sessionId;
    nc.target = config_.target;
    nc.clock = config_.clock;
    nc.sink = config_.sink;
    nc.qpcToleranceTicks = config_.qpcToleranceTicks;
    ingest_ = std::make_unique<PresentMonCsvIngest>(std::move(nc), registry_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_ = PresentMonState::Running;
    }
    reader_ = std::thread([this] { readerLoop(); });

    // Startup confirmation: PresentMon reports a failed trace start (no rights, name clash) by exiting within a moment.
    const auto deadline = Clock::now() + config_.startupGrace;
    for (;;) {
        if (process_->wait(std::chrono::milliseconds(50)).ok()) break;
        if (auto seen = etwSessionExists(sessionName_); seen && seen.value()) {
            std::lock_guard<std::mutex> lock(mutex_);
            startConfirmedByEtw_ = true;
            return Ok();
        }
        if (Clock::now() >= deadline) return Ok();   // still running: nothing has gone wrong so far
    }
    // It exited already: wait for the reader to see the end of the stream so the exit code and stderr are final.
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::seconds(10), [this] { return readerDone_; });
    if (failure_) return *failure_;
    return Ok();
}

void PresentMonSession::checkAmbiguity(bool force) {
    const auto now = Clock::now();
    if (!force && now - lastAmbiguityCheck_ < std::chrono::seconds(1)) return;
    lastAmbiguityCheck_ = now;
    const auto r = registry_.recommend();
    if (r.status == RecommendationStatus::Ambiguous && r.candidates != lastAmbiguousCandidates_) {
        lastAmbiguousCandidates_ = r.candidates;
        emit("stream_ambiguous", nlohmann::json{{"candidates", r.candidates}, {"reason", r.reason}});
    }
}

void PresentMonSession::readerLoop() {
    std::vector<char> buffer(64 * 1024);
    for (;;) {
        auto n = process_->readStdout(buffer.data(), buffer.size());
        if (!n || n.value() == 0) break;
        const std::string_view chunk(buffer.data(), n.value());
        if (raw_.is_open() && !rawFailed_) {
            raw_.write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
            if (!raw_) {
                std::lock_guard<std::mutex> lock(mutex_);
                rawFailed_ = true;
            }
        }
        ingest_->feed(chunk);
        checkAmbiguity();
        if (!abortRequested_.load() && ingest_->failed()) {
            // The output is not interpretable: stop the provider instead of collecting data nobody can use.
            const IngestStats st = ingest_->stats();
            Error e = st.schemaError ? *st.schemaError
                                     : makeError(ErrorCode::UnsupportedFormat, Subsystem::Capture,
                                                 "PresentMon wrote UTF-16 text, so its output was not a pipe.", "the stream starts with a UTF-16 byte order mark");
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!failure_) failure_ = e;
            }
            abortRequested_.store(true);
            emit("provider_schema_mismatch", nlohmann::json(e));
            (void)stopEtwSession(sessionName_);
            (void)process_->killJob(1);   // the whole job: a helper's own children would otherwise keep the pipe open
            // keep draining until end of stream
        }
    }
    onReaderFinished();
}

void PresentMonSession::onReaderFinished() {
    ingest_->finish();
    checkAmbiguity(/*force=*/true);   // the final picture, whatever the throttle says
    std::uint32_t code = 0;
    bool haveCode = false;
    if (auto w = process_->wait(std::chrono::seconds(5))) {
        code = w.value();
        haveCode = true;
    }
    (void)process_->waitStderrDrained(std::chrono::seconds(2));
    const std::string errText = process_->stderrTail();
    // Phase 1: decide what this end of stream means (nothing is committed yet).
    PresentMonState newState = PresentMonState::Running;
    std::optional<Error> newFailure;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        finalStderr_ = errText;
        if (haveCode) exitCode_ = code;
        if (state_ == PresentMonState::Running) {
            if (failure_) {
                newState = PresentMonState::Failed;   // schema failure set by the reader
                newFailure = failure_;
            } else if (!haveCode) {
                newFailure = makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "PresentMon did not exit after its output ended.");
                newState = PresentMonState::Failed;
            } else if (code == 0) {
                newState = PresentMonState::Stopped;   // ended by itself: the --timed safety net, or a helper that finished
            } else {
                newFailure = mapPresentMonExit(code, errText);
                newState = PresentMonState::Failed;
            }
        }
    }
    // Events go out before the state becomes visible, so whoever sees Failed/Stopped also sees the matching events.
    if (newState == PresentMonState::Failed) {
        emit("provider_failure", nlohmann::json{{"exit_code", haveCode ? nlohmann::json(code) : nlohmann::json(nullptr)},
                                                {"error", newFailure ? nlohmann::json(*newFailure) : nlohmann::json(nullptr)}});
    }
    if (!errText.empty()) emit("provider_stderr", nlohmann::json{{"tail", errText}});
    {
        // Phase 2: commit, unless stop() took over in the meantime.
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == PresentMonState::Running && newState != PresentMonState::Running) {
            state_ = newState;
            if (newFailure) failure_ = newFailure;
        }
        readerDone_ = true;
    }
    cv_.notify_all();
}

Result<StopResult> PresentMonSession::stop(bool forced) {
    std::lock_guard<std::mutex> stopLock(stopMutex_);
    bool alreadyEnded = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopResult_) return *stopResult_;
        if (state_ == PresentMonState::NotStarted)
            return makeError(ErrorCode::InvalidState, Subsystem::Capture, "The PresentMon session was never started.");
        alreadyEnded = state_ == PresentMonState::Stopped || state_ == PresentMonState::Failed;
        if (!alreadyEnded) state_ = PresentMonState::Stopping;
    }

    StopResult result;
    const auto t0 = Clock::now();
    if (alreadyEnded) {
        // Nothing to wait for. Still make sure our own named session cannot outlive a provider that died.
        (void)stopEtwSession(sessionName_);
        result.kind = StopKind::AlreadyEnded;
    } else {
        bool needForce = forced;
        if (!forced) {
            const auto stopped = stopEtwSession(sessionName_);
            if (!stopped) result.note = "stopping the trace session failed: " + stopped.error().userMessage;
            else if (stopped.value() == EtwStopOutcome::NotFound) result.note = "the trace session was not running when the stop was requested";
            const auto exited = process_->wait(config_.gracefulStopTimeout);
            if (exited) {
                result.processExitLatency = since(t0);
                result.exitCode = exited.value();
            } else {
                needForce = true;
                result.note += (result.note.empty() ? "" : "; ") + std::string("PresentMon did not exit within the graceful stop timeout");
            }
        }
        if (needForce) {
            (void)process_->terminate(1);
            (void)process_->killJob();
            const auto exited = process_->wait(std::chrono::seconds(5));
            if (exited) result.exitCode = exited.value();
            // The ETW session survives the process being killed, so stop it by name now.
            (void)stopEtwSession(sessionName_);
            result.kind = StopKind::Forced;
        } else {
            result.kind = result.exitCode && *result.exitCode != 0 ? StopKind::ProviderFailed : StopKind::Graceful;
        }
    }

    // Keep reading until end of stream, then join.
    if (reader_.joinable()) reader_.join();
    result.shutdownLatency = since(t0);
    if (!result.exitCode) {
        std::lock_guard<std::mutex> lock(mutex_);
        result.exitCode = exitCode_;
    }

    // Our named session must be gone.
    if (auto left = etwSessionExists(sessionName_); left && left.value()) {
        (void)stopEtwSession(sessionName_);
        if (auto again = etwSessionExists(sessionName_); again && again.value()) result.etwSessionLeftOver = true;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (result.kind == StopKind::ProviderFailed && !failure_) failure_ = mapPresentMonExit(*result.exitCode, finalStderr_);
        forcedStop_ = result.kind == StopKind::Forced;
        state_ = result.kind == StopKind::ProviderFailed ? PresentMonState::Failed : PresentMonState::Stopped;
        stopResult_ = result;
    }
    if (result.kind == StopKind::Forced) emit("provider_forced_stop", nlohmann::json{{"reason", result.note}});
    emit("provider_stopped", nlohmann::json{{"kind", std::string(toString(result.kind))}, {"shutdown_latency_ms", result.shutdownLatency.count()}});
    return result;
}

PresentMonStats PresentMonSession::stats() const {
    PresentMonStats s;
    s.etwSessionName = sessionName_;
    if (ingest_) s.ingest = ingest_->stats();
    if (process_) s.stderrTail = process_->stderrTail();
    std::lock_guard<std::mutex> lock(mutex_);
    s.state = state_;
    s.exitCode = exitCode_;
    s.forcedStop = forcedStop_;
    s.startConfirmedByEtw = startConfirmedByEtw_;
    s.rawRetentionFailed = rawFailed_;
    if (stopResult_) s.shutdownLatencyMs = stopResult_->shutdownLatency.count();
    return s;
}

}  // namespace ludoris::capture::presentmon
