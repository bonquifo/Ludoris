#pragma once
// The frame rate of the last second of a running capture, for the live readout. Worked out from the frames' own times,
// because frames arrive from the collector in bursts. No reading is better than an old one.
#include "capture_events.h"

#include <chrono>
#include <deque>
#include <mutex>
#include <optional>

namespace ludoris::capture {

class LiveRate {
public:
    using Time = std::chrono::steady_clock::time_point;
    struct Reading {
        double fps = 0;
        double frameMs = 0;   // average over the same frames
        std::optional<double> shownFps;   // frames that reached the screen in the same second, when known
    };

    // Takes app_frame samples, or app_present ones from a collector that reports nothing else.
    void add(const FrameSample& frame, Time arrived = std::chrono::steady_clock::now());
    // Empty before the first frame, and once nothing has arrived for a few seconds.
    std::optional<Reading> read(Time now = std::chrono::steady_clock::now()) const;
    void reset();

private:
    struct Frame {
        std::int64_t elapsedNs = 0;
        double ms = 0;
    };
    mutable std::mutex m_;
    std::deque<Frame> frames_;           // the newest second, by frame time
    std::deque<Frame> shown_;            // the same for frames shown on screen
    std::optional<FrameDomain> domain_;  // the series in use; never mixed
    Time lastArrival_{};
};

// Passes everything on to `next`, and feeds the meter on the way.
class MeteredSink final : public ICaptureSink {
public:
    MeteredSink(ICaptureSink& next, LiveRate& rate) : next_(next), rate_(rate) {}
    void onFrame(FrameSample&& frame) override {
        rate_.add(frame);
        next_.onFrame(std::move(frame));
    }
    void onSensor(SensorSample&& sample) override { next_.onSensor(std::move(sample)); }
    void onEvent(CaptureEvent&& event) override { next_.onEvent(std::move(event)); }

private:
    ICaptureSink& next_;
    LiveRate& rate_;
};

}  // namespace ludoris::capture
