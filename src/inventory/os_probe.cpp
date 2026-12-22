#include "os_probe.h"

#include "../platform/process_token.h"
#include "text_util.h"

#include <windows.h>

namespace ludoris::inventory {

Measured<std::string> interpretHwSchMode(std::optional<unsigned> value) {
    const SourceRef src{"registry:HKLM\\SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\HwSchMode", "", "system"};
    if (!value)
        return Measured<std::string>::missing(MetricStatus::NotCollected,
                                              "HwSchMode is not set; the OS default for the installed GPU applies and the registry cannot say whether it is on",
                                              src);
    switch (*value) {
        case 1: return Measured<std::string>::ok("disabled (HwSchMode=1)", src);
        case 2: return Measured<std::string>::ok("enabled (HwSchMode=2)", src);
        default:
            return Measured<std::string>::missing(MetricStatus::Unsupported, "unrecognized HwSchMode value " + std::to_string(*value), src);
    }
}

Result<OsInfo> OsProbe::query() {
    const OsFacts facts = queryOsFacts();
    if (facts.version.empty())
        return makeError(ErrorCode::Unavailable, Subsystem::Inventory, "The Windows version could not be read.", "RtlGetVersion unavailable");
    OsInfo info;
    info.build = facts.version;

    wchar_t text[64]{};
    DWORD size = sizeof(text);
    const SourceRef dvSource{"registry:HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\DisplayVersion", "", "system"};
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion", RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS)
        info.displayVersion = Measured<std::string>::ok(wideToUtf8(text), dvSource);
    else
        info.displayVersion = Measured<std::string>::missing(MetricStatus::NotCollected, "DisplayVersion is not present in the registry", dvSource);

    DWORD mode = 0;
    DWORD modeSize = sizeof(mode);
    std::optional<unsigned> hw;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", RRF_RT_REG_DWORD, nullptr, &mode, &modeSize) == ERROR_SUCCESS) hw = mode;
    info.hagsState = interpretHwSchMode(hw);
    return info;
}

}  // namespace ludoris::inventory
