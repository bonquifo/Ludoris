#include "qpc.h"

#include <windows.h>

namespace ludoris {

namespace {
constexpr std::int64_t kFiletimeToUnixEpoch100ns = 116444736000000000LL;

std::int64_t filetimeToUnixMicros(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (static_cast<std::int64_t>(u.QuadPart) - kFiletimeToUnixEpoch100ns) / 10;
}
}  // namespace

std::int64_t QpcClock::frequency() {
    static const std::int64_t f = [] {
        LARGE_INTEGER v;
        QueryPerformanceFrequency(&v);  // cannot fail on supported Windows versions
        return static_cast<std::int64_t>(v.QuadPart);
    }();
    return f;
}

std::int64_t QpcClock::now() {
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return static_cast<std::int64_t>(v.QuadPart);
}

std::int64_t utcNowMicros() {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    return filetimeToUnixMicros(ft);
}

ClockMetadata captureClockPairing() {
    ClockMetadata best;
    best.qpcFrequency = QpcClock::frequency();
    std::int64_t bestBracket = INT64_MAX;
    for (int i = 0; i < 3; ++i) {
        const std::int64_t q0 = QpcClock::now();
        FILETIME ft;
        GetSystemTimePreciseAsFileTime(&ft);
        const std::int64_t q1 = QpcClock::now();
        const std::int64_t bracket = q1 - q0;
        if (bracket < bestBracket) {
            bestBracket = bracket;
            best.originQpcTicks = q0 + bracket / 2;
            best.originUtcMicros = filetimeToUnixMicros(ft);
            best.bracketTicks = bracket;
        }
    }
    return best;
}

}  // namespace ludoris
