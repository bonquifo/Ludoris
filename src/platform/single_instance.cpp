#include "single_instance.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>

namespace ludoris {
namespace {

constexpr std::size_t kRequestChars = 32768;   // the longest path Windows accepts, with its terminator

// Runs `use` on the shared path while holding the mutex. False if either could not be had.
template <class Use>
bool withRequest(HANDLE mutex, HANDLE mapping, Use use) {
    if (!mutex || !mapping) return false;
    const DWORD wait = WaitForSingleObject(mutex, 2000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) return false;
    auto* text = static_cast<wchar_t*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kRequestChars * sizeof(wchar_t)));
    if (text) {
        use(text);
        UnmapViewOfFile(text);
    }
    ReleaseMutex(mutex);
    return text != nullptr;
}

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
    out.request_.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                          static_cast<DWORD>(kRequestChars * sizeof(wchar_t)), (L"Local\\Ludoris.open." + name).c_str()));
    return out;
}

void SingleInstance::askToShow(const std::wstring& path) const {
    if (!path.empty() && path.size() < kRequestChars)
        withRequest(mutex_.get(), request_.get(), [&path](wchar_t* text) {
            std::copy(path.begin(), path.end(), text);
            text[path.size()] = L'\0';
        });
    AllowSetForegroundWindow(ASFW_ANY);   // the player just started this program, so it may hand that right over
    if (event_) SetEvent(event_.get());
}

std::wstring SingleInstance::takeRequestedPath() const {
    std::wstring path;
    withRequest(mutex_.get(), request_.get(), [&path](wchar_t* text) {
        path.assign(text, std::find(text, text + kRequestChars, L'\0'));
        text[0] = L'\0';
    });
    return path;
}

}  // namespace ludoris
