#include "console_ctrl.h"

#include <windows.h>

#include <atomic>

namespace ludoris {

namespace {
std::atomic<std::stop_source*> g_source{nullptr};

BOOL WINAPI handler(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            if (auto* s = g_source.load()) s->request_stop();
            return TRUE;
        default:
            return FALSE;
    }
}
}  // namespace

void installConsoleStopHandler(std::stop_source& source) {
    g_source.store(&source);
    SetConsoleCtrlHandler(handler, TRUE);
}

}  // namespace ludoris
