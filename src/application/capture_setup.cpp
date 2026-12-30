#include "capture_setup.h"

#include "../capture/default_deps.h"
#include "../storage/preferences.h"
#include "protection_policy.h"

namespace ludoris::application {
namespace {

nlohmann::json preference(storage::Store& store, const char* key) {
    storage::PreferenceService preferences(store);
    const auto entry = preferences.get(key);
    return entry ? entry.value().value : nlohmann::json(nullptr);
}

}  // namespace

CaptureLimits captureLimits(storage::Store& store) {
    CaptureLimits out;
    const auto number = [&](const char* key, std::int64_t fallback) {
        const auto value = preference(store, key);
        return value.is_number_integer() ? value.get<std::int64_t>() : fallback;
    };
    out.sampleIntervalMs = static_cast<int>(number("capture.sample_interval_ms", out.sampleIntervalMs));
    out.recordLimitSeconds = static_cast<int>(number("capture.record_limit_s", out.recordLimitSeconds));
    out.detailedLimitSeconds = static_cast<int>(number("capture.detailed_limit_s", out.detailedLimitSeconds));
    out.armTimeoutSeconds = static_cast<int>(number("capture.arm_timeout_s", out.armTimeoutSeconds));
    out.maxSpoolBytes = number("capture.spool_max_bytes", out.maxSpoolBytes);
    const auto retain = preference(store, "capture.retain_raw");
    out.retainRaw = retain.is_boolean() && retain.get<bool>();
    return out;
}

Result<CaptureRequest> captureRequest(storage::Store& store, inventory::HardwareService& hardware, const CaptureChoices& choices) {
    CaptureRequest request;
    request.gameId = choices.game;
    request.conditions = choices.conditions;
    const auto saved = preference(store, "hardware.selected_adapter");
    std::optional<std::string> preferred;
    if (saved.is_string()) preferred = saved.get<std::string>();
    LUDORIS_TRY(adapter, capture::chooseCaptureAdapter(hardware, std::nullopt, preferred));
    request.adapterId = adapter.value().adapterKey;

    const CaptureLimits limits = captureLimits(store);
    request.sampleIntervalMs = limits.sampleIntervalMs;
    request.recordLimitSeconds = limits.recordLimitSeconds;
    request.armTimeoutSeconds = choices.armTimeoutSeconds.value_or(limits.armTimeoutSeconds);
    request.maxSpoolBytes = limits.maxSpoolBytes;
    request.retainRaw = limits.retainRaw;
    const auto pcLatency = preference(store, "capture.pc_latency");
    request.trackPcLatency = !(pcLatency.is_boolean() && !pcLatency.get<bool>());
    const auto hybrid = preference(store, "capture.hybrid_present");
    request.trackHybridPresent = !(hybrid.is_boolean() && !hybrid.get<bool>());
    request.scopes.hardwareCounters = choices.hardwareCounters;
    const auto threads = preference(store, "capture.sample_threads");
    request.scopes.threadSampling = !(threads.is_boolean() && !threads.get<bool>());
    // Careful mode: decided here from what is known, and again when the game is found.
    const ProtectionPlan protection = planProtection(protectionState(store, choices.game));
    request.threadSkipReason = protection.threadSkipReason;
    request.scopes.stopOnTargetExit = choices.stopOnExit;
    request.scopes.overlay = choices.overlay && protection.readout;
    if (choices.detailedTrace) {
        request.kind = SessionKind::Detailed;
        request.scopes.detailedTrace = true;
        request.scopes.acceptedSystemTraceDisclosure = choices.acceptedDisclosure;
        request.recordLimitSeconds = limits.detailedLimitSeconds;
    }
    return request;
}

bool captureUnavailable(const capture::PreflightReport& report) {
    for (const auto& item : report.items)
        if (item.status == "blocked" && (item.id == "frames.presentmon" || item.id == "etw.realtime_rights")) return true;
    return false;
}

}  // namespace ludoris::application
