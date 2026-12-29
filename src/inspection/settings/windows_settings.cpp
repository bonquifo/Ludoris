#include "windows_settings.h"

#include "../../platform/text.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace ludoris::inspection::settings {

namespace {

std::wstring joined(const std::wstring& prefix, const wchar_t* key) {
    return prefix.empty() ? std::wstring(key) : prefix + L"\\" + key;
}

std::optional<DWORD> readDword(HKEY root, const std::wstring& key, const wchar_t* value) {
    DWORD data = 0;
    DWORD size = sizeof data;
    if (RegGetValueW(root, key.c_str(), value, RRF_RT_REG_DWORD, nullptr, &data, &size) != ERROR_SUCCESS) return std::nullopt;
    return data;
}

std::optional<std::string> readString(HKEY root, const std::wstring& key, const std::wstring& value) {
    std::vector<wchar_t> buffer(2048);
    DWORD bytes = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
    if (RegGetValueW(root, key.c_str(), value.c_str(), RRF_RT_REG_SZ, nullptr, buffer.data(), &bytes) != ERROR_SUCCESS)
        return std::nullopt;
    return toUtf8(buffer.data());
}

// "GpuPreference=2;SwapEffectUpgradeEnable=1;" -> the value of one name.
std::optional<std::string> pairValue(const std::string& text, const std::string& name) {
    std::size_t at = 0;
    while (at < text.size()) {
        auto end = text.find(';', at);
        if (end == std::string::npos) end = text.size();
        const std::string part = text.substr(at, end - at);
        const auto eq = part.find('=');
        if (eq != std::string::npos && part.substr(0, eq) == name) return part.substr(eq + 1);
        at = end + 1;
    }
    return std::nullopt;
}

std::string powerPlanName(const std::string& id) {
    if (id == "381b4222-f694-41f0-9685-ff5bb260df2e") return "balanced";
    if (id == "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c") return "high_performance";
    if (id == "e9a42b02-d5df-448d-aa00-03f14749eb61") return "ultimate";
    if (id == "a1841308-3541-4fab-bc81-f71556f20b4a") return "power_saver";
    return "other";
}

}  // namespace

WindowsSettings readWindowsSettings(const std::filesystem::path& executable, const SettingsRoots& roots) {
    WindowsSettings out;
    if (const auto mode = readDword(roots.machineRoot,
                                    joined(roots.machinePrefix, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers"),
                                    L"HwSchMode")) {
        if (*mode == 2) out.hardwareScheduling = true;
        if (*mode == 1) out.hardwareScheduling = false;
    }

    const std::wstring gameBar = joined(roots.userPrefix, L"Software\\Microsoft\\GameBar");
    const auto gameMode = readDword(roots.userRoot, gameBar, L"AutoGameModeEnabled");
    out.gameMode = !gameMode ? "default" : *gameMode != 0 ? "on" : "off";

    const std::wstring preferences = joined(roots.userPrefix, L"Software\\Microsoft\\DirectX\\UserGpuPreferences");
    const auto own = readString(roots.userRoot, preferences, executable.wstring());
    const auto global = readString(roots.userRoot, preferences, L"DirectXUserGlobalSettings");
    out.gpuPreference = "default";
    if (own) {
        const auto preference = pairValue(*own, "GpuPreference");
        if (preference == "1") out.gpuPreference = "power_saving";
        if (preference == "2") out.gpuPreference = "high_performance";
    }
    const auto option = [&](const char* name) -> std::optional<bool> {
        for (const auto& source : {own, global}) {
            if (!source) continue;
            const auto v = pairValue(*source, name);
            if (v == "1") return true;
            if (v == "0") return false;
        }
        return std::nullopt;
    };
    out.windowedOptimizations = option("SwapEffectUpgradeEnable");
    out.variableRefreshOptimization = option("VRROptimizeEnable");

    if (roots.powerPlanId) {
        if (const auto id = roots.powerPlanId()) out.powerPlan = powerPlanName(*id);
    }
    return out;
}

}  // namespace ludoris::inspection::settings
