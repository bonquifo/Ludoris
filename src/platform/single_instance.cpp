#include "single_instance.h"

#include <windows.h>

#include <cstdint>

namespace ludoris {
namespace {

// A short, stable name for a folder path (FNV-1a over the lower-cased path).
std::wstring nameFor(std::wstring key) {
    CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
    std::uint64_t hash = 14695981039346656037ULL;
    for (const wchar_t c : key) hash = (hash ^ static_cast<std::uint64_t>(c)) * 1099511628211ULL;
    return std::to_wstring(hash);
}

}  // namespace

SingleInstance SingleInstance::claim(const std::wstring& key) {
    const std::wstring name = nameFor(key);
    SingleInstance out;
    out.event_.reset(CreateEventW(nullptr, FALSE, FALSE, (L"Local\\Ludoris.show." + name).c_str()));
    out.mutex_.reset(CreateMutexW(nullptr, FALSE, (L"Local\\Ludoris.instance." + name).c_str()));
    out.first_ = !(out.mutex_ && GetLastError() == ERROR_ALREADY_EXISTS);
    return out;
}

void SingleInstance::askToShow() const {
    AllowSetForegroundWindow(ASFW_ANY);   // the player just started this program, so it may hand that right over
    if (event_) SetEvent(event_.get());
}

}  // namespace ludoris
