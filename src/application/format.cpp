#include "format.h"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace ludoris::application {

std::string number(std::optional<double> value, int decimals) {
    if (!value || !std::isfinite(*value)) return kDash;
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", decimals, *value);
    std::string text(buffer);
    const auto point = text.find('.');
    const auto first = static_cast<std::ptrdiff_t>(text[0] == '-' ? 1 : 0);
    for (auto i = static_cast<std::ptrdiff_t>(point == std::string::npos ? text.size() : point) - 3; i > first; i -= 3)
        text.insert(static_cast<std::size_t>(i), 1, ',');
    return text;
}

std::string number(const Measured<double>& value, int decimals) {
    return value.hasValue() ? number(value.value, decimals) : kDash;
}

std::string duration(std::optional<std::int64_t> nanoseconds) {
    if (!nanoseconds || *nanoseconds < 0) return kDash;
    const std::int64_t seconds = (*nanoseconds + 500'000'000) / 1'000'000'000;
    char buffer[48];
    if (seconds < 60) std::snprintf(buffer, sizeof buffer, "%lld s", static_cast<long long>(seconds));
    else if (seconds < 3600) std::snprintf(buffer, sizeof buffer, "%lld min", static_cast<long long>((seconds + 30) / 60));
    else {
        const std::int64_t minutes = (seconds + 30) / 60;
        std::snprintf(buffer, sizeof buffer, "%lld h %02lld min", static_cast<long long>(minutes / 60),
                      static_cast<long long>(minutes % 60));
    }
    return buffer;
}

std::string clock(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0) return kDash;
    const auto whole = static_cast<long long>(seconds);
    char buffer[48];
    if (whole < 3600) std::snprintf(buffer, sizeof buffer, "%02lld:%02lld", whole / 60, whole % 60);
    else std::snprintf(buffer, sizeof buffer, "%lld:%02lld:%02lld", whole / 3600, whole / 60 % 60, whole % 60);
    return buffer;
}

std::string day(UtcMicros when, UtcMicros now, int offsetMinutes) {
    using namespace std::chrono;
    const auto localDay = [offsetMinutes](UtcMicros t) {
        return floor<days>(sys_time<microseconds>{microseconds{t.value}} + minutes{offsetMinutes});
    };
    const auto then = localDay(when);
    const auto today = localDay(now);
    if (then == today) return "Today";
    if (then == today - days{1}) return "Yesterday";
    static constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const year_month_day date{then};
    return std::to_string(static_cast<unsigned>(date.day())) + " " + kMonths[static_cast<unsigned>(date.month()) - 1] + " " +
           std::to_string(static_cast<int>(date.year()));
}

std::string bytes(std::optional<std::int64_t> value) {
    if (!value || *value < 0) return kDash;
    constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
    const double gib = static_cast<double>(*value) / kGiB;
    if (gib >= 1000) return number(gib / 1024.0, gib / 1024.0 < 10 ? 1 : 0) + " TB";
    if (gib >= 1) return number(gib, gib < 10 && std::fabs(gib - std::round(gib)) > 0.05 ? 1 : 0) + " GB";
    return number(static_cast<double>(*value) / (1024.0 * 1024.0), 0) + " MB";
}

}  // namespace ludoris::application
