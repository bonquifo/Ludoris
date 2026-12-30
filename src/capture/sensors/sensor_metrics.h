#pragma once
// Stable metric ids, units and source names the sensor sampler emits (B3.5). One place, so the analysis layer and the
// tests refer to the same strings.
#include "adapter_attribution.h"

#include <string>
#include <string_view>

namespace ludoris::capture::sensor_metrics {

// Ids that do not depend on the machine.
inline constexpr std::string_view kCpuProcessCores = "cpu.process.cores";                         // unit core_equivalents
inline constexpr std::string_view kCpuProcessPercent = "cpu.process.percent_of_system";           // unit percent
inline constexpr std::string_view kCpuSystemPercent = "cpu.system.percent";
inline constexpr std::string_view kCpuPackagePower = "cpu.package_power_w";                       // unit watts
inline constexpr std::string_view kMemProcessWorkingSet = "memory.process.working_set_bytes";
inline constexpr std::string_view kMemProcessPrivate = "memory.process.private_bytes";
inline constexpr std::string_view kMemProcessPageFaults = "memory.process.page_faults_per_s";
inline constexpr std::string_view kMemSystemAvailable = "memory.system.available_bytes";
inline constexpr std::string_view kMemSystemCommit = "memory.system.commit_bytes";
inline constexpr std::string_view kMemSystemCommitLimit = "memory.system.commit_limit_bytes";
inline constexpr std::string_view kIoProcessRead = "io.process.read_bytes_per_s";
inline constexpr std::string_view kIoProcessWrite = "io.process.write_bytes_per_s";
inline constexpr std::string_view kDiskMapping = "disk.mapping";                                  // state of the volume -> disk mapping
inline constexpr std::string_view kGpuProcessEngine = "gpu.process.engine";                      // state when no engine group exists
inline constexpr std::string_view kGpuProcessMemDedicated = "gpu.process.memory_dedicated_bytes";
inline constexpr std::string_view kGpuProcessMemShared = "gpu.process.memory_shared_bytes";

inline constexpr std::string_view kProcessIoNote = "process I/O, not physical disk";
inline constexpr std::string_view kDeviceAggregateNote = "device aggregate (all processes on the adapter), not this process";
inline constexpr std::string_view kOsReportedVramNote = "OS-reported (WDDM) per-process GPU memory";

// Adapter keys contain ':' and '.', which would be ambiguous in a dotted id: "pci:0000:01:00.0" -> "pci_0000_01_00_0".
inline std::string keyToken(std::string_view adapterKey) {
    std::string out;
    for (const char c : adapterKey) {
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        out.push_back(alnum ? (c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) : '_');
    }
    return out.empty() ? std::string("unselected") : out;
}

// Process, core and thread readings added by GAME_INSIGHT_PLAN WP2.
inline constexpr std::string_view kProcessVirtualBytes = "mem.process.virtual_bytes";
inline constexpr std::string_view kProcessThreads = "process.threads";
inline constexpr std::string_view kProcessHandles = "process.handles";
inline constexpr std::string_view kCoreBusy = "cpu.core.busy_percent";          // entity: "<group>,<number>"
inline constexpr std::string_view kCorePerformance = "cpu.core.performance_percent";
inline constexpr std::string_view kThreadCores = "thread.cpu_cores";            // entity: the thread's ordinal in the recording
inline constexpr std::string_view kBusiestThreadCores = "cpu.process.busiest_thread_cores";

inline std::string gpuDeviceId(std::string_view adapterKey, std::string_view suffix) {
    return "gpu." + keyToken(adapterKey) + "." + std::string(suffix);
}
inline std::string diskId(int diskNumber, std::string_view suffix) { return "disk." + std::to_string(diskNumber) + "." + std::string(suffix); }
inline std::string gpuEngineId(std::string_view luid, std::string_view normalizedEngineType) {
    return "gpu.process.engine." + std::string(luid) + "." + std::string(normalizedEngineType) + ".percent";
}
inline std::string gpuProcessMemId(std::string_view base, std::string_view luid) { return std::string(base) + "." + std::string(luid); }
inline std::string gpuAdapterMemId(std::string_view luid, std::string_view suffix) {
    return "gpu.adapter." + std::string(luid) + "." + std::string(suffix);
}

}  // namespace ludoris::capture::sensor_metrics
