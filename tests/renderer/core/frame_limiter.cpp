#include "frame_limiter.h"

#include <cmath>

namespace ludoris::renderer {

void FrameLimiter::configure(double capFps) {
    periodTicks_ = capFps > 0 ? static_cast<double>(freq_) / capFps : 0.0;
    anchored_ = false;
    n_ = 0;
}

std::int64_t FrameLimiter::nextDeadline(std::int64_t nowTicks) {
    if (!enabled()) return 0;
    if (!anchored_) {
        anchored_ = true;
        anchor_ = nowTicks;
        n_ = 0;
        return nowTicks;
    }
    ++n_;
    std::int64_t deadline = anchor_ + static_cast<std::int64_t>(std::llround(static_cast<double>(n_) * periodTicks_));
    if (nowTicks > deadline + static_cast<std::int64_t>(periodTicks_ * resync_)) {
        // Fell far behind (hitch, suspended, debugger): restart the schedule from now rather than racing to catch up.
        anchor_ = nowTicks;
        n_ = 0;
        deadline = nowTicks;
        ++resyncs_;
    }
    return deadline;
}

}  // namespace ludoris::renderer
