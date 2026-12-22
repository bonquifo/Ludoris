#pragma once
// UTF-8 <-> UTF-16 helpers and small formatting helpers shared by the inventory providers.
#include <cstdint>
#include <string>
#include <string_view>

namespace ludoris::inventory {

std::string wideToUtf8(std::wstring_view w);
std::wstring utf8ToWide(std::string_view s);

// Hex formatting of a Windows LUID as "0x" + 16 lower-case hex digits (session-local identifier).
std::string formatLuid(std::uint32_t highPart, std::uint32_t lowPart);

// Trims ASCII spaces, tabs, CR/LF and NULs from both ends.
std::string trimAscii(std::string_view s);

}  // namespace ludoris::inventory
