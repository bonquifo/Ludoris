#include "session_clock.h"

#include "../platform/qpc.h"

namespace ludoris::capture {

SessionClock SessionClock::start() { return SessionClock(captureClockPairing()); }

SessionClock SessionClock::fromMetadata(const ClockMetadata& metadata) { return SessionClock(metadata); }

std::int64_t SessionClock::nowQpc() const { return QpcClock::now(); }

bool QpcMonitor::observe(std::int64_t qpc) {
    bool regression = false;
    if (haveLast_ && qpc + tolerance_ < last_) {
        regression = true;
        ++segments_;
    }
    last_ = qpc;
    haveLast_ = true;
    return regression;
}

}  // namespace ludoris::capture
