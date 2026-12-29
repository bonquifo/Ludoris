#pragma once
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace ludoris {

// UTF-8 <-> UTF-16 (Windows wide strings). Invalid sequences are replaced, never cause UB.
std::string toUtf8(std::wstring_view wide);
std::wstring fromUtf8(std::string_view utf8);

// std::filesystem::path <-> UTF-8 string. C++20 u8string() returns char8_t; these hide the cast.
std::string pathToUtf8(const std::filesystem::path& p);
std::filesystem::path pathFromUtf8(std::string_view utf8);

// A name a game or driver chose, made safe to show and store: control characters, text-direction controls and other
// invisible format characters are dropped, and at most `maxChars` characters are kept. Plain text only.
std::string sanitizeName(std::wstring_view wide, std::size_t maxChars = 64);

// Whether every character exists in this PC's Windows code page. Programs that take their command line as narrow text
// (Java's launcher does) lose the others.
bool fitsAnsiCodePage(std::wstring_view wide);

}  // namespace ludoris
