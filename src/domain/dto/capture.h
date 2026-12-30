#pragma once
#include "../conditions.h"
#include "../measured.h"
#include "../units.h"
#include "../uuid.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris {

enum class CaptureState { Idle, Preflight, Armed, Recording, Stopping, Finalizing, Completed, Canceled, Discarded,
                          Failed, Interrupted };
LUDORIS_ENUM(CaptureState, {CaptureState::Idle, "idle"}, {CaptureState::Preflight, "preflight"},
             {CaptureState::Armed, "armed"}, {CaptureState::Recording, "recording"},
             {CaptureState::Stopping, "stopping"}, {CaptureState::Finalizing, "finalizing"},
             {CaptureState::Completed, "completed"}, {CaptureState::Canceled, "canceled"},
             {CaptureState::Discarded, "discarded"}, {CaptureState::Failed, "failed"},
             {CaptureState::Interrupted, "interrupted"})

enum class StopReason { None, UserStop, UserDiscard, TargetExit, RecordLimit, StorageLimit, DiskFull, ProviderFailure,
                        Suspend, AppExit, RightsDenied, ArmTimeout, Forced };
LUDORIS_ENUM(StopReason, {StopReason::None, "none"}, {StopReason::UserStop, "user_stop"},
             {StopReason::UserDiscard, "user_discard"}, {StopReason::TargetExit, "target_exit"},
             {StopReason::RecordLimit, "record_limit"}, {StopReason::StorageLimit, "storage_limit"},
             {StopReason::DiskFull, "disk_full"}, {StopReason::ProviderFailure, "provider_failure"},
             {StopReason::Suspend, "suspend"}, {StopReason::AppExit, "app_exit"},
             {StopReason::RightsDenied, "rights_denied"}, {StopReason::ArmTimeout, "arm_timeout"},
             {StopReason::Forced, "forced"})

enum class SessionKind { Baseline, Detailed };
LUDORIS_ENUM(SessionKind, {SessionKind::Baseline, "baseline"}, {SessionKind::Detailed, "detailed"})

enum class SessionOrigin { Local, Imported };
LUDORIS_ENUM(SessionOrigin, {SessionOrigin::Local, "local"}, {SessionOrigin::Imported, "imported"})

struct CaptureScopes {
    bool frameTiming = true;           // required for a baseline capture
    bool hardwareCounters = true;
    bool detailedTrace = false;        // explicit opt-in; separate session kind
    bool stopOnTargetExit = true;
    bool acceptedSystemTraceDisclosure = false;  // must be true to start a detailed trace
    bool overlay = false;              // Ludoris showed its readout over the game: kept so runs can be told apart
    bool threadSampling = true;        // thread names and processor use, with the lowest query right
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CaptureScopes, frameTiming, hardwareCounters, detailedTrace,
                                                stopOnTargetExit, acceptedSystemTraceDisclosure, overlay, threadSampling)

struct CaptureRequest {
    GameId gameId;
    BuildId buildId;
    TestConditions conditions;
    std::string adapterId;             // adapterKey of the selected NVIDIA adapter
    SessionKind kind = SessionKind::Baseline;
    int sampleIntervalMs = 1000;
    int armTimeoutSeconds = 600;
    int recordLimitSeconds = 0;   // 0 = until the game closes
    std::int64_t maxSpoolBytes = 2048LL * 1024 * 1024;
    bool retainRaw = false;
    bool trackPcLatency = true;                // PresentMon's PC Latency column
    bool trackHybridPresent = true;            // PresentMon's hybrid present column
    CaptureScopes scopes;
    std::optional<std::uint32_t> attachPid;   // explicit existing process; identity is still verified
    std::string threadSkipReason;             // non-empty: the game's threads are not opened (anti-cheat)
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CaptureRequest, gameId, buildId, conditions, adapterId, kind,
                                                sampleIntervalMs, armTimeoutSeconds, recordLimitSeconds, maxSpoolBytes,
                                                retainRaw, scopes, attachPid, threadSkipReason, trackPcLatency, trackHybridPresent)

struct ProcessIdentity {
    std::uint32_t pid = 0;
    std::int64_t creationFiletime = 0;         // 100 ns ticks since 1601; pairs with pid to defeat PID reuse
    std::string imageFileId;                   // volume serial + file id of the verified executable image
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ProcessIdentity, pid, creationFiletime, imageFileId)

struct CaptureStatus {
    SessionId sessionId;
    CaptureState state = CaptureState::Idle;
    std::optional<ProcessIdentity> process;
    std::string adapterAttribution;            // verified | mismatch | not_nvidia | ambiguous | pending
    ElapsedNs elapsed;
    std::int64_t framesReceived = 0;
    std::int64_t framesLost = 0;
    std::int64_t framesDropped = 0;            // dropped at the queue, not display drops
    std::map<std::string, MetricStatus> capabilityStatuses;
    StopReason stopReason = StopReason::None;
    std::optional<double> liveFps;             // the last second, while recording; absent when no frames are arriving
    std::optional<double> liveFrameMs;
    std::optional<double> liveShownFps;        // frames reaching the screen in the same second
    bool readout = true;                       // false once the launch check turned the in-game readout off
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CaptureStatus, sessionId, state, process, adapterAttribution, elapsed,
                                                framesReceived, framesLost, framesDropped, capabilityStatuses, stopReason,
                                                liveFps, liveFrameMs, liveShownFps, readout)

// Frame-time metric semantics (never mixed within one result).
enum class FrameDomain { AppFrame, AppPresent, Displayed, Generated };
LUDORIS_ENUM(FrameDomain, {FrameDomain::AppFrame, "app_frame"}, {FrameDomain::AppPresent, "app_present"},
             {FrameDomain::Displayed, "displayed"}, {FrameDomain::Generated, "generated"})

enum class FrameType { Application, Generated, Unknown };
LUDORIS_ENUM(FrameType, {FrameType::Application, "application"}, {FrameType::Generated, "generated"},
             {FrameType::Unknown, "unknown"})

enum class DisplayOutcome { Displayed, Dropped, Unknown };
LUDORIS_ENUM(DisplayOutcome, {DisplayOutcome::Displayed, "displayed"}, {DisplayOutcome::Dropped, "dropped"},
             {DisplayOutcome::Unknown, "unknown"})

// How a present reached the screen (PresentMon's PresentMode column).
enum class PresentModeKind {
    Unknown,
    HardwareLegacyFlip,
    HardwareLegacyCopy,
    HardwareIndependentFlip,
    ComposedFlip,
    ComposedCopyGpuGdi,
    ComposedCopyCpuGdi,
    ComposedAtlas,
    HardwareComposedIndependentFlip,
    Other
};
LUDORIS_ENUM(PresentModeKind, {PresentModeKind::Unknown, "unknown"}, {PresentModeKind::HardwareLegacyFlip, "hardware_legacy_flip"},
             {PresentModeKind::HardwareLegacyCopy, "hardware_legacy_copy"},
             {PresentModeKind::HardwareIndependentFlip, "hardware_independent_flip"}, {PresentModeKind::ComposedFlip, "composed_flip"},
             {PresentModeKind::ComposedCopyGpuGdi, "composed_copy_gpu_gdi"}, {PresentModeKind::ComposedCopyCpuGdi, "composed_copy_cpu_gdi"},
             {PresentModeKind::ComposedAtlas, "composed_atlas"},
             {PresentModeKind::HardwareComposedIndependentFlip, "hardware_composed_independent_flip"}, {PresentModeKind::Other, "other"})

// The presentation settings of one present. Each part is absent when PresentMon did not report it.
struct PresentInfo {
    PresentModeKind mode = PresentModeKind::Unknown;
    std::optional<std::int32_t> syncInterval;
    std::optional<bool> allowsTearing;
    std::optional<std::uint32_t> flags;
    bool operator==(const PresentInfo&) const = default;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PresentInfo, mode, syncInterval, allowsTearing, flags)

struct FrameSample {
    SessionId session;
    ProcessIdentity process;
    std::string swapchainKey;
    std::uint64_t providerSequence = 0;        // PresentId when available, else a row counter
    FrameType frameType = FrameType::Unknown;
    std::int64_t qpcTicks = 0;
    ElapsedNs elapsed;
    FrameDomain domain = FrameDomain::AppFrame;
    Milliseconds duration;
    DisplayOutcome displayOutcome = DisplayOutcome::Unknown;
    std::optional<double> cpuBusyMs;           // absent = not available (never 0)
    std::optional<double> cpuWaitMs;
    std::optional<double> gpuBusyMs;
    std::optional<double> gpuWaitMs;
    // Carried once per present, on its first application-domain sample.
    std::optional<double> inPresentApiMs;      // time the game spent inside Present
    std::optional<double> untilDisplayedMs;    // present start to shown on screen
    std::optional<double> gpuLatencyMs;        // present to the graphics card starting the frame
    std::optional<double> gpuTimeMs;           // graphics card from start to finish
    std::optional<double> animationErrorMs;    // may be negative
    std::optional<double> pcLatencyMs;         // the game's PC Latency events, when it sends them
    std::optional<bool> hybridPresent;         // copied between graphics adapters
    std::optional<PresentInfo> presentation;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FrameSample, session, process, swapchainKey, providerSequence, frameType,
                                                qpcTicks, elapsed, domain, duration, displayOutcome, cpuBusyMs,
                                                cpuWaitMs, gpuBusyMs, gpuWaitMs, inPresentApiMs, untilDisplayedMs,
                                                gpuLatencyMs, gpuTimeMs, animationErrorMs, pcLatencyMs, hybridPresent, presentation)

enum class MetricScope { System, Device, Process, Thread };
LUDORIS_ENUM(MetricScope, {MetricScope::System, "system"}, {MetricScope::Device, "device"},
             {MetricScope::Process, "process"}, {MetricScope::Thread, "thread"})

struct SensorSample {
    SessionId session;
    ElapsedNs intervalStart;
    ElapsedNs intervalEnd;
    std::string source;
    MetricScope scope = MetricScope::System;
    std::string metricId;
    std::string entityId;                      // adapter key, pid, volume ...
    std::string unit;
    std::optional<double> value;               // absent unless status == Ok
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SensorSample, session, intervalStart, intervalEnd, source, scope,
                                                metricId, entityId, unit, value, status, reason)

}  // namespace ludoris
