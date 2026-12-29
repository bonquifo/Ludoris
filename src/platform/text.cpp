#include "text.h"

#include <windows.h>

namespace ludoris {

std::string toUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring fromUtf8(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), size);
    return out;
}

std::string pathToUtf8(const std::filesystem::path& p) { return toUtf8(p.native()); }
std::filesystem::path pathFromUtf8(std::string_view utf8) { return std::filesystem::path(fromUtf8(utf8)); }

bool fitsAnsiCodePage(std::wstring_view wide) {
    if (wide.empty() || GetACP() == CP_UTF8) return true;
    BOOL lost = FALSE;
    const int size = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, &lost);
    return size > 0 && !lost;
}

std::string sanitizeName(std::wstring_view wide, std::size_t maxChars) {
    std::wstring out;
    std::size_t chars = 0;
    for (std::size_t i = 0; i < wide.size() && chars < maxChars; ++i) {
        const wchar_t c = wide[i];
        const bool control = c < 0x20 || (c >= 0x7F && c <= 0x9F);
        const bool format = c == 0x061C || (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) ||
                            (c >= 0x2060 && c <= 0x2069) || c == 0xFEFF;
        if (control || format) continue;
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 1 < wide.size() && wide[i + 1] >= 0xDC00 && wide[i + 1] <= 0xDFFF) {
                out += c;
                out += wide[++i];
                ++chars;
            }
            continue;   // a lone half of a surrogate pair is dropped
        }
        if (c >= 0xDC00 && c <= 0xDFFF) continue;
        out += c;
        ++chars;
    }
    return toUtf8(out);
}

}  // namespace ludoris
