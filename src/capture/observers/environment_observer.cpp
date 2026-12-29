#include "environment_observer.h"

#include <windows.h>

#include <optional>

namespace ludoris::capture {

EnvironmentObserver::~EnvironmentObserver() { (void)stop(); }

void EnvironmentObserver::fact(const std::string& kind, nlohmann::json value) {
    const auto now = ctx_.clock->nowElapsed().valueOr(ElapsedNs{0});
    ctx_.sink->onEvent(factEvent(kind, now, std::move(value)));
}

Status EnvironmentObserver::start(const ProviderContext& ctx) {
    if (thread_.joinable()) return makeError(ErrorCode::InvalidState, Subsystem::Capture, "The observer is already running.");
    if (!ctx.sink || !ctx.clock) return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "The observer needs a clock and a sink.");
    ctx_ = ctx;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent_)
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The observer could not create its stop event.",
                         "Windows error " + std::to_string(GetLastError()));
    try {
        thread_ = std::thread([this] { run(); });
    } catch (const std::system_error& e) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The observer thread could not be started.", e.what());
    }
    return Ok();
}

void EnvironmentObserver::run() {
    SetThreadDescription(GetCurrentThread(), L"ludoris-observer");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    const auto measure = [&](const char* when) {
        if (!options_.shaderCache) return;
        const auto caches = options_.shaderCache->measure(ctx_.gameExecutable);
        ++cacheMeasures_;
        nlohmann::json list = nlohmann::json::array();
        for (const auto& c : caches) list.push_back(c);
        fact("shader_cache", {{"when", when}, {"caches", std::move(list)}});
    };
    // Settings first: they are what was in force when the recording began.
    if (options_.snapshot)
        for (auto& [kind, value] : options_.snapshot(ctx_.gameExecutable)) fact(kind, std::move(value));
    measure("start");

    std::optional<DisplayReading> last;
    const auto look = [&] {
        if (!options_.display) return;
        const auto now = options_.display->read(ctx_.process.pid);
        if (!now || (last && *last == *now)) return;
        last = now;
        ++displayReadings_;
        nlohmann::json value = *now;
        value["at_s"] = static_cast<double>(ctx_.clock->nowElapsed().valueOr(ElapsedNs{0}).value) / 1e9;
        fact("display", std::move(value));
    };
    look();
    while (WaitForSingleObject(stopEvent_, static_cast<DWORD>(options_.pollMs)) == WAIT_TIMEOUT) look();
    measure("end");
}

ProviderStopReport EnvironmentObserver::stop() {
    ProviderStopReport report;
    if (!thread_.joinable()) return report;
    SetEvent(stopEvent_);
    thread_.join();
    CloseHandle(stopEvent_);
    stopEvent_ = nullptr;
    report.detail = {{"display_modes_seen", displayReadings_}, {"shader_cache_measures", cacheMeasures_}};
    report.released = {"observer thread joined", "stop event closed"};
    return report;
}

}  // namespace ludoris::capture
