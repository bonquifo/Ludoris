#pragma once
// B3.8: what CaptureService needs from the data providers (PresentMon adapter, sensor sampler, detailed ETW). Real
// implementations live in src\capture; tests inject scripted ones behind this interface.
#include "../domain/dto/capture.h"
#include "capture_events.h"
#include "session_clock.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace ludoris::capture {

struct ProviderContext {
    SessionId session;
    ProcessIdentity process;
    HANDLE processHandle = nullptr;                 // borrowed; valid until the session ends
    const SessionClock* clock = nullptr;
    ICaptureSink* sink = nullptr;
    std::string adapterKey;                         // the selected NVIDIA adapter
    std::filesystem::path gameExecutable;           // the game's saved program file; empty when unknown
    std::filesystem::path stagingDir;               // where an optional raw file may be written
    bool retainRaw = false;
    bool trackPcLatency = true;
    bool trackHybridPresent = true;
    int sampleIntervalMs = 1000;
    int recordLimitSeconds = 0;
    // A provider reports an unrecoverable failure here (pipe break, helper exit, schema mismatch, rights).
    std::function<void(StopReason, const Error&)> onFailure;
    // The attribution provider reports verified | mismatch | not_nvidia | ambiguous with its evidence.
    std::function<void(const std::string& status, const nlohmann::json& evidence)> onAttribution;
};

struct ProviderStopReport {
    bool forced = false;                            // the graceful path did not finish and the owned helper was terminated
    std::string stderrTail;
    nlohmann::json detail = nlohmann::json::object();   // stats, shutdown latency, released handles/sessions
    std::vector<std::string> released;              // what was cleaned up (handles, ETW session names, threads)
};

class ICaptureProvider {
public:
    virtual ~ICaptureProvider() = default;
    virtual std::string name() const = 0;
    // Starts delivering to ctx.sink. Must not block for long. Errors are explicit (rights_denied, provider_failure, ...).
    virtual Status start(const ProviderContext& ctx) = 0;
    // Stops delivery, joins threads and releases every handle/trace session it owns. Never throws.
    virtual ProviderStopReport stop() = 0;
    // Version strings and settings stored with the session.
    virtual nlohmann::json versions() const { return nlohmann::json::object(); }
};

}  // namespace ludoris::capture
