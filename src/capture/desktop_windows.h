#pragma once
// The program windows on the desktop: which process owns each, its caption and whether it fills its monitor. Only
// positions, styles and captions are asked for; nothing is sent to a window and no process is opened here.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ludoris::capture {

struct TopWindow {
    std::uint32_t pid = 0;
    std::string title;
    bool fullScreen = false;   // covers its whole monitor without a title bar (exclusive or borderless)
    bool foreground = false;
};

class IDesktopWindows {
public:
    virtual ~IDesktopWindows() = default;
    // Visible top-level program windows, minimized ones included; tool windows and owned dialogs are left out.
    virtual std::vector<TopWindow> list() = 0;
};

std::unique_ptr<IDesktopWindows> makeSystemDesktopWindows();

}  // namespace ludoris::capture
