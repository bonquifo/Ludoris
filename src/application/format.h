#pragma once
// Display text shared by all screens. A missing value is always the dash, never a zero.
#include "../domain/measured.h"
#include "../domain/units.h"

#include <cstdint>
#include <optional>
#include <string>

namespace ludoris::application {

inline constexpr const char* kDash = "\xE2\x80\x94";      // "—"
inline constexpr const char* kDot = " \xC2\xB7 ";         // " · "

// Fixed decimals with thousands separators ("6,000"), or the dash.
std::string number(std::optional<double> value, int decimals = 1);
std::string number(const Measured<double>& value, int decimals = 1);

// "12 min", "45 s", "1 h 05 min"; the dash when unknown.
std::string duration(std::optional<std::int64_t> nanoseconds);
// Position on a session clock: "07:14", or "1:07:14" from one hour.
std::string clock(double seconds);

// "Today", "Yesterday" or "12 Mar 2026" in local time; "offsetMinutes" is local minus UTC.
std::string day(UtcMicros when, UtcMicros now, int offsetMinutes);

// Binary sizes as hardware is sold: "12 GB", "1.5 TB", "618 GB".
std::string bytes(std::optional<std::int64_t> value);

}  // namespace ludoris::application
