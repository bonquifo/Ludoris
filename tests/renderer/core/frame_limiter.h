#pragma once
// Frame pacing math for --cap-fps. The caller sleeps (on a waitable timer) until the returned deadline; this class
// only computes deadlines. Deadlines are anchored (anchor + n*period) so wake-up lateness never accumulates, and a
// stall longer than `resyncPeriods` re-anchors instead of bursting frames to catch up.
#include <cstdint>

namespace ludoris::renderer {

class FrameLimiter {
public:
    explicit FrameLimiter(std::int64_t qpcFrequency, int resyncPeriods = 2) : freq_(qpcFrequency), resync_(resyncPeriods) {}

    // capFps <= 0 disables the limiter. Re-anchors on the next call to nextDeadline.
    void configure(double capFps);
    bool enabled() const { return periodTicks_ > 0; }
    double periodTicks() const { return periodTicks_; }

    // Deadline (QPC ticks) at which the next frame should be presented. The first call returns `nowTicks`.
    // Returns 0 when disabled.
    std::int64_t nextDeadline(std::int64_t nowTicks);

    std::int64_t resyncCount() const { return resyncs_; }

private:
    std::int64_t freq_;
    int resync_;
    double periodTicks_ = 0;
    bool anchored_ = false;
    std::int64_t anchor_ = 0;
    std::int64_t n_ = 0;
    std::int64_t resyncs_ = 0;
};

}  // namespace ludoris::renderer
