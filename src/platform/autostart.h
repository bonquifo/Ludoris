#pragma once
// "Start with Windows": one value in the current user's Run key, written only when the player turns the setting on and
// removed when they turn it off. No elevation, no service, no scheduled task.
#include "../domain/result.h"

#include <filesystem>

namespace ludoris {

inline constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// `key` is under HKEY_CURRENT_USER; tests pass their own.
Status setStartWithWindows(bool enabled, const std::filesystem::path& program, const wchar_t* key = kRunKey);
// True when the value exists and names `program`.
bool startsWithWindows(const std::filesystem::path& program, const wchar_t* key = kRunKey);

}  // namespace ludoris
