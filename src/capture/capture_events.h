#pragma once
// Contract between capture providers (PresentMon adapter, sensors, ETW consumer) and the capture pipeline.
#include "../domain/dto/capture.h"

#include <string>

namespace ludoris::capture {

// A noteworthy occurrence during capture, stored in the session timeline. `kind` is a stable snake_case name, e.g.
// ambiguous_process, stream_ambiguous, queue_overflow, duplicate_rows_dropped, qpc_regression, provider_stderr.
struct CaptureEvent {
    std::string kind;
    ElapsedNs at;
    nlohmann::json detail = nlohmann::json::object();
};

// Receives normalized data from provider threads. Implementations must be thread-safe, non-blocking (they push into
// bounded queues and count overflow) and must never throw.
class ICaptureSink {
public:
    virtual ~ICaptureSink() = default;
    virtual void onFrame(FrameSample&& frame) = 0;
    virtual void onSensor(SensorSample&& sample) = 0;
    virtual void onEvent(CaptureEvent&& event) = 0;
};

}  // namespace ludoris::capture
