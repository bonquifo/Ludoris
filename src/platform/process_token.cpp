#include "process_token.h"

#include "win_handle.h"

#include <windows.h>
#include <sddl.h>

#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace ludoris {

namespace {
bool tokenGroupEnabled(const wchar_t* sidString) {
    PSID sid = nullptr;
    if (!ConvertStringSidToSidW(sidString, &sid)) return false;
    BOOL member = FALSE;
    const BOOL ok = CheckTokenMembership(nullptr, sid, &member);
    LocalFree(sid);
    return ok && member;
}
}  // namespace

Result<TokenFacts> queryTokenFacts() {
    TokenFacts facts;
    UniqueHandle token;
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
        return makeError(ErrorCode::IoError, Subsystem::Platform, "Could not read the process token.",
                         "OpenProcessToken failed: " + std::to_string(GetLastError()));
    token.reset(raw);

    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &size))
        facts.elevated = elevation.TokenIsElevated != 0;

    facts.performanceLogUsersMember = tokenGroupEnabled(L"S-1-5-32-559");
    facts.administratorsEnabled = tokenGroupEnabled(L"S-1-5-32-544");

    DWORD needed = 0;
    GetTokenInformation(token.get(), TokenPrivileges, nullptr, 0, &needed);
    if (needed > 0) {
        std::vector<unsigned char> buffer(needed);
        if (GetTokenInformation(token.get(), TokenPrivileges, buffer.data(), needed, &needed)) {
            auto* privileges = reinterpret_cast<TOKEN_PRIVILEGES*>(buffer.data());
            LUID profileLuid{};
            if (LookupPrivilegeValueW(nullptr, L"SeSystemProfilePrivilege", &profileLuid)) {
                for (DWORD i = 0; i < privileges->PrivilegeCount; ++i) {
                    const auto& l = privileges->Privileges[i].Luid;
                    if (l.LowPart == profileLuid.LowPart && l.HighPart == profileLuid.HighPart) {
                        facts.systemProfilePrivilegePresent = true;
                        break;
                    }
                }
            }
        }
    }
    return facts;
}

OsFacts queryOsFacts() {
    OsFacts facts;
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) {
            RTL_OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                facts.buildNumber = info.dwBuildNumber;
                DWORD ubr = 0;
                DWORD ubrSize = sizeof(ubr);
                const bool haveUbr = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR",
                                                  RRF_RT_REG_DWORD, nullptr, &ubr, &ubrSize) == ERROR_SUCCESS;
                facts.version = std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion) + "." +
                                std::to_string(info.dwBuildNumber) + (haveUbr ? "." + std::to_string(ubr) : "");
            }
        }
    }
    facts.logicalProcessors = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return facts;
}

}  // namespace ludoris
