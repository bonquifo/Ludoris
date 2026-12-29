#include "observer_sources.h"

#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <string>
#include <vector>

namespace ludoris::capture {

void to_json(nlohmann::json& j, const DisplayReading& d) {
    j = nlohmann::json{{"width", d.width},
                       {"height", d.height},
                       {"refresh_numerator", d.refreshNumerator},
                       {"refresh_denominator", d.refreshDenominator},
                       {"refresh_hz", d.refreshHz},
                       {"hdr", d.hdr ? nlohmann::json(*d.hdr) : nlohmann::json(nullptr)},
                       {"max_refresh_hz", d.maxRefreshHz ? nlohmann::json(*d.maxRefreshHz) : nlohmann::json(nullptr)}};
}

namespace {

struct WindowSearch {
    DWORD pid = 0;
    HWND best = nullptr;
    long long area = 0;
};

// The game's main window: the largest visible, unowned, uncloaked program window of its process.
BOOL CALLBACK findMainWindow(HWND hwnd, LPARAM data) {
    auto& search = *reinterpret_cast<WindowSearch*>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search.pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
    RECT r{};
    if (!GetWindowRect(hwnd, &r)) return TRUE;
    const long long area = static_cast<long long>(r.right - r.left) * static_cast<long long>(r.bottom - r.top);
    if (area > search.area) {
        search.area = area;
        search.best = hwnd;
    }
    return TRUE;
}

std::optional<double> highestRefresh(const wchar_t* device, int width, int height) {
    double best = 0;
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    for (DWORD i = 0; EnumDisplaySettingsW(device, i, &mode); ++i) {
        if (static_cast<int>(mode.dmPelsWidth) == width && static_cast<int>(mode.dmPelsHeight) == height)
            best = std::max(best, static_cast<double>(mode.dmDisplayFrequency));
    }
    return best > 1 ? std::optional<double>(best) : std::nullopt;
}

class SystemDisplaySource final : public IDisplaySource {
public:
    std::optional<DisplayReading> read(std::uint32_t pid) override {
        WindowSearch search;
        search.pid = pid;
        EnumWindows(findMainWindow, reinterpret_cast<LPARAM>(&search));
        if (!search.best) return std::nullopt;
        const HMONITOR monitor = MonitorFromWindow(search.best, MONITOR_DEFAULTTONEAREST);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!monitor || !GetMonitorInfoW(monitor, &info)) return std::nullopt;

        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return std::nullopt;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS)
            return std::nullopt;
        paths.resize(pathCount);
        modes.resize(modeCount);
        for (const auto& path : paths) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
            name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            name.header.size = sizeof(name);
            name.header.adapterId = path.sourceInfo.adapterId;
            name.header.id = path.sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS || wcscmp(name.viewGdiDeviceName, info.szDevice) != 0) continue;
            const UINT32 index = path.sourceInfo.modeInfoIdx;
            if (index == DISPLAYCONFIG_PATH_MODE_IDX_INVALID || index >= modes.size() || modes[index].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE)
                return std::nullopt;
            const auto& rational = path.targetInfo.refreshRate;
            if (rational.Denominator == 0 || rational.Numerator == 0) return std::nullopt;
            DisplayReading reading;
            reading.width = static_cast<int>(modes[index].sourceMode.width);
            reading.height = static_cast<int>(modes[index].sourceMode.height);
            reading.refreshNumerator = rational.Numerator;
            reading.refreshDenominator = rational.Denominator;
            reading.refreshHz = static_cast<double>(rational.Numerator) / static_cast<double>(rational.Denominator);
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
            color.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
            color.header.size = sizeof(color);
            color.header.adapterId = path.targetInfo.adapterId;
            color.header.id = path.targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS) reading.hdr = color.advancedColorEnabled != 0;
            reading.maxRefreshHz = highestRefreshCached(info.szDevice, reading.width, reading.height);
            return reading;
        }
        return std::nullopt;
    }

private:
    // Listing every display mode takes tens of milliseconds, and the answer changes only with the screen or resolution.
    std::optional<double> highestRefreshCached(const wchar_t* device, int width, int height) {
        if (cachedDevice_ != device || cachedWidth_ != width || cachedHeight_ != height) {
            cachedDevice_ = device;
            cachedWidth_ = width;
            cachedHeight_ = height;
            cachedRefresh_ = highestRefresh(device, width, height);
        }
        return cachedRefresh_;
    }

    std::wstring cachedDevice_;
    int cachedWidth_ = 0;
    int cachedHeight_ = 0;
    std::optional<double> cachedRefresh_;
};

}  // namespace

std::shared_ptr<IDisplaySource> makeSystemDisplaySource() { return std::make_shared<SystemDisplaySource>(); }

}  // namespace ludoris::capture
