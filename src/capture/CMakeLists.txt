# Capture (C1, C2): clock, process watcher, owned child processes, PresentMon adapter, sensors, spool, CaptureService.
# All sources under this directory are picked up automatically (ludoris_add_library globs recursively).
ludoris_add_library(ludoris_capture LINK ludoris_domain ludoris_platform ludoris_storage ludoris_inventory)
target_link_libraries(ludoris_capture PUBLIC pdh psapi advapi32 tdh powrprof dwmapi)
