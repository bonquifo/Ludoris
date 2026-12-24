#include "desktop_windows.h"

#include "../platform/text.h"

#include <windows.h>
#include <dwmapi.h>

namespace ludoris::capture {
namespace {

bool fillsItsMonitor(HWND hwnd) {
    if (IsIconic(hwnd) || (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;
    RECT window{};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof monitor;
    if (!GetWindowRect(hwnd, &window) || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    const RECT& screen = monitor.rcMonitor;
    return window.left <= screen.left && window.top <= screen.top && window.right >= screen.right && window.bottom >= screen.bottom;
}

BOOL CALLBACK collect(HWND hwnd, LPARAM data) {
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) || (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    DWORD cloaked = 0;   // hidden by the system (a suspended app, or a window on another virtual desktop)
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
    TopWindow out;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    out.pid = pid;
    out.fullScreen = fillsItsMonitor(hwnd);
    out.foreground = hwnd == GetForegroundWindow();
    wchar_t title[256];
    const int length = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    out.title = toUtf8({title, static_cast<std::size_t>(length > 0 ? length : 0)});
    if (!out.title.empty() || out.fullScreen) reinterpret_cast<std::vector<TopWindow>*>(data)->push_back(std::move(out));
    return TRUE;
}

class SystemDesktopWindows final : public IDesktopWindows {
public:
    std::vector<TopWindow> list() override {
        std::vector<TopWindow> out;
        EnumWindows(collect, reinterpret_cast<LPARAM>(&out));
        return out;
    }
};

}  // namespace

std::unique_ptr<IDesktopWindows> makeSystemDesktopWindows() { return std::make_unique<SystemDesktopWindows>(); }

}  // namespace ludoris::capture
