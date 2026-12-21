# Primary technical references

Consult upstream documentation for the selected pinned version when implementing. This index was checked for the collection approach on 2026-12-21. Links to additional platform documentation are navigation starting points. The specification proposes a stack and initial test thresholds; it does not assert tested compatibility or redistributability. Review license/terms and pin a compatible revision. PresentMon versions differ, notably in frame metrics and SDK/service dependencies. Do not assume a documented flag exists in every release.

## Graphics frame collection and hardware

- [PresentMon repository and components](https://github.com/GameTechDev/PresentMon) — console, ETW analyzer/library, service and UI components. Pick an appropriate backend for supported rights, no overlay.
- [PresentMon console documentation](https://github.com/GameTechDev/PresentMon/blob/main/README-ConsoleApplication.md) — targeting, timestamps, output options and metric semantics. Pin a release and use that release's corresponding documentation.
- [PresentMon service/API documentation](https://github.com/GameTechDev/PresentMon/blob/main/README-Service.md) — SDK/service compatibility and dependencies. No silent service installation.
- [NVIDIA NVML device queries](https://docs.nvidia.com/deploy/nvml-api/latest/api/group__nvmlDeviceQueries.html) — identity, VRAM, utilization, PCIe, clocks, power and return statuses. WDDM accounting and support vary.
- [DXGI adapter 3 QueryVideoMemoryInfo](https://learn.microsoft.com/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo) — process budget; calling it in Ludoris is not measurement of the game.
- [NVIDIA NVAPI](https://developer.nvidia.com/rtx/graphics/nvapi) — optional graphics hardware capabilities. Verify support/licensing.

## Windows collection and file analysis

- [QueryPerformanceCounter guidance](https://learn.microsoft.com/windows/win32/sysinfo/acquiring-high-resolution-time-stamps) — high-resolution elapsed-time clock, independent of UTC.
- [ETW session control](https://learn.microsoft.com/windows/win32/etw/controlling-event-tracing-sessions) — privileges and protection of sensitive system events.
- [ETW session configuration](https://learn.microsoft.com/windows/win32/etw/configuring-and-starting-an-event-tracing-session) — session start, enabling providers, stop and owned session handles.
- [GetProcessTimes](https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes) — process time across threads.
- [GetSystemTimes](https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes) — CPU timing and processor group caveats.
- [GetProcessMemoryInfo](https://learn.microsoft.com/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo) — memory counters and access rights.
- [Win32 API reference](https://learn.microsoft.com/windows/win32/api/) — process identity, CPU topology, storage, I/O and supported PDH APIs.
- [Microsoft PE/COFF format](https://learn.microsoft.com/windows/win32/debug/pe-format) — PE header/import/resource bounds and interpretation.
- [Ghidra upstream](https://github.com/NationalSecurityAgency/ghidra) — optional locally installed headless analysis, supported versions, licensing and original documentation.

## Build and persistence

- [CMake presets](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html)
- [SQLite documentation](https://sqlite.org/docs.html)
- [Qt 6 documentation](https://doc.qt.io/qt-6/) — native Widgets, model/view, QSystemTrayIcon, accessibility; review distribution/licensing before packaging.

These sources support collection design and API limitations. Diagnostic thresholds, data models, prediction logic, capture budget and implementation gates in this package are proposed project requirements and need experimental validation.
