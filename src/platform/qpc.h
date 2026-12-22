#pragma once
#include "../domain/time.h"

#include <cstdint>

namespace ludoris {

class QpcClock {
public:
    static std::int64_t frequency();  // ticks per second; constant for the lifetime of the boot
    static std::int64_t now();        // current ticks
};

// Pairs QPC with UTC three times and keeps the tightest bracket. UTC is for display only.
ClockMetadata captureClockPairing();

// Microseconds since the Unix epoch from the system clock (precise).
std::int64_t utcNowMicros();

}  // namespace ludoris
