#include "autostart.h"

#include <windows.h>

#include <string>

namespace ludoris {

namespace {

constexpr const wchar_t* kValue = L"Ludoris";

std::wstring command(const std::filesystem::path& program) { return L"\"" + program.wstring() + L"\" --background"; }

}  // namespace

Status setStartWithWindows(bool enabled, const std::filesystem::path& program, const wchar_t* key) {
    HKEY handle = nullptr;
    LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr);
    if (status == ERROR_SUCCESS) {
        if (enabled) {
            const std::wstring text = command(program);
            status = RegSetValueExW(handle, kValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()),
                                    static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
        } else {
            status = RegDeleteValueW(handle, kValue);
            if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
        }
        RegCloseKey(handle);
    }
    if (status != ERROR_SUCCESS)
        return makeError(ErrorCode::IoError, Subsystem::Platform, "Windows did not accept the startup setting.",
                         "registry error " + std::to_string(status));
    return Ok();
}

bool startsWithWindows(const std::filesystem::path& program, const wchar_t* key) {
    wchar_t buffer[2048]{};
    DWORD bytes = sizeof buffer - sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, key, kValue, RRF_RT_REG_SZ, nullptr, buffer, &bytes) != ERROR_SUCCESS) return false;
    return command(program) == buffer;
}

}  // namespace ludoris
