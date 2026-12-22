#pragma once
// B3.1: the session time base. Every timestamp in a session is nanoseconds since one QPC origin; UTC is for display only.
#include "../domain/time.h"

#include <atomic>

namespace ludoris::capture {

class SessionClock {
public:
    // Captures the origin QPC and a tight QPC/UTC pairing (see captureClockPairing()).
    static SessionClock start();
    // Test hook: a clock with a chosen origin and frequency.
    static SessionClock fromMetadata(const ClockMetadata& metadata);

    const ClockMetadata& metadata() const { return metadata_; }
    std::int64_t nowQpc() const;
    // QPC ticks -> elapsed ns relative to the origin (negative before the origin). Overflow is reported, never wrapped.
    Result<ElapsedNs> toElapsed(std::int64_t qpcTicks) const { return elapsedSince(metadata_.originQpcTicks, qpcTicks, metadata_.qpcFrequency); }
    Result<ElapsedNs> nowElapsed() const { return toElapsed(nowQpc()); }

private:
    explicit SessionClock(ClockMetadata m) : metadata_(std::move(m)) {}
    ClockMetadata metadata_;
};

// Detects QPC regressions (a timestamp that goes backwards by more than `toleranceTicks`) so the pipeline can start a new
// segment instead of producing negative intervals. Not thread-safe; one instance per stream.
class QpcMonitor {
public:
    explicit QpcMonitor(std::int64_t toleranceTicks = 0) : tolerance_(toleranceTicks) {}
    // Returns true when `qpc` is a regression relative to the previous observation (the observation is still recorded).
    bool observe(std::int64_t qpc);
    int segments() const { return segments_; }

private:
    std::int64_t tolerance_;
    std::int64_t last_ = 0;
    bool haveLast_ = false;
    int segments_ = 1;
};

}  // namespace ludoris::capture
