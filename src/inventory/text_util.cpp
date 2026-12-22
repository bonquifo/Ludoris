#include "text_util.h"

#include <windows.h>

#include <cstdio>

namespace ludoris::inventory {

std::string wideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string formatLuid(std::uint32_t highPart, std::uint32_t lowPart) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%08x%08x", highPart, lowPart);
    return buf;
}

std::string trimAscii(std::string_view s) {
    auto isTrim = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0'; };
    size_t b = 0;
    size_t e = s.size();
    while (b < e && isTrim(s[b])) ++b;
    while (e > b && isTrim(s[e - 1])) --e;
    return std::string(s.substr(b, e - b));
}

}  // namespace ludoris::inventory
