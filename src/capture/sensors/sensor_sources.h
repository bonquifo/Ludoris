#pragma once
// B3.5: the operating-system readings the 1 Hz sampler needs, behind one interface so tests can script them. Every reading
// is a Measured<T>: a value only with status Ok, otherwise a status and a reason. Counters are cumulative where the OS gives
// them cumulatively (the tick engine computes deltas and rates); PDH-cooked rates are passed through.
//
// Threading: open() is called once on the sampler thread, then every other function on that same thread only, then
// close() after the thread was joined. Implementations need no locking.
#include "../../domain/measured.h"
#include "../../inventory/providers.h"
#include "adapter_attribution.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::capture {

struct SensorTarget {
    std::uint32_t pid = 0;
    HANDLE processHandle = nullptr;     // borrowed, query rights only; never closed here
    std::string adapterKey;             // the selected NVIDIA adapter
};

// What open() learned about the target. Statuses explain every missing piece.
struct SensorTargetInfo {
    std::vector<AdapterIdentity> adapters;          // every hardware adapter (for LUID -> adapter in the attribution)
    Measured<AdapterIdentity> selected;             // the selected adapter; non-ok when it cannot be resolved
    Measured<int> diskNumber;                       // physical disk number of the volume holding the process image
    std::string volume;                             // "C:" when known
};

struct ProcessCpuTimes {
    std::uint64_t kernel100ns = 0;
    std::uint64_t user100ns = 0;
};
struct SystemCpuTimes {                             // GetSystemTimes: kernel time includes idle time
    std::uint64_t idle100ns = 0;
    std::uint64_t kernel100ns = 0;
    std::uint64_t user100ns = 0;
};
struct ProcessMemoryCounters {
    std::uint64_t workingSetBytes = 0;
    std::uint64_t privateBytes = 0;
    std::uint64_t pageFaultCount = 0;               // monotonic
};
struct SystemMemoryCounters {
    std::uint64_t availablePhysicalBytes = 0;
    std::uint64_t commitTotalBytes = 0;
    std::uint64_t commitLimitBytes = 0;
};
struct ProcessIoTotals {
    std::uint64_t readBytes = 0;                    // cumulative; includes every handle type (files, pipes, devices)
    std::uint64_t writeBytes = 0;
};

// One PDH counter instance with its cooked value (Measured<double>: NotCollected while PDH is still priming a counter).
struct PdhInstanceValue {
    std::string instance;                           // e.g. "pid_1234_luid_0x00000000_0x0001D5C7_phys_0_eng_0_engtype_3D"
    Measured<double> value;
};
// One PDH counter set for the target. `status` is the state of the counter set itself (Unsupported = no such counter on
// this Windows, Denied = no access); with Ok and no items there are simply no instances right now.
struct PdhGroup {
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
    std::vector<PdhInstanceValue> items;
};
struct DiskPdhReading {
    Measured<double> readBytesPerSecond;
    Measured<double> readsPerSecond;
    Measured<double> avgReadSeconds;                // "Avg. Disk sec/Read"
    Measured<double> queueLength;
};
// Process-wide counters from the "Process V2" performance object, found by process id (never by name).
struct ProcessCounterReading {
    Measured<double> virtualBytes;
    Measured<double> threadCount;
    Measured<double> handleCount;
};
struct CoreReading {
    std::string instance;                           // "<group>,<number>"
    Measured<double> busyPercent;
    Measured<double> performancePercent;            // above 100 means boosting over the base clock
};

// One thread of the game, seen with the lowest query right (THREAD_QUERY_LIMITED_INFORMATION). Nothing is read from the
// game's memory: the description is what the thread set about itself, and the times are kernel accounting.
struct ThreadReading {
    std::uint32_t tid = 0;
    std::uint64_t creation100ns = 0;                // tells a reused thread id apart
    std::uint64_t cpu100ns = 0;                     // kernel + user time so far
    std::string name;                               // sanitized; empty when the thread has none
};
struct ThreadsReading {
    std::vector<ThreadReading> threads;             // threads that could be opened
    int total = 0;                                  // threads the process had when they were last listed
    bool listed = true;                             // `total` was counted for this reading
    int denied = 0;                                 // threads that could not be opened (counted once each)
    bool truncated = false;                         // more threads than are followed
};

struct PdhSnapshot {
    PdhGroup gpuEngine;                             // GPU Engine(pid_<pid>_*)\Utilization Percentage
    PdhGroup gpuProcessDedicated;                   // GPU Process Memory(pid_<pid>_*)\Dedicated Usage
    PdhGroup gpuProcessShared;                      // GPU Process Memory(pid_<pid>_*)\Shared Usage
    PdhGroup gpuAdapterDedicated;                   // GPU Adapter Memory(<selected luid>_*)\Dedicated Usage (device aggregate)
    PdhGroup gpuAdapterShared;
    DiskPdhReading disk;                            // the mapped physical disk
    std::optional<ProcessCounterReading> process;   // absent when the source does not collect these
    std::vector<CoreReading> cores;                 // per logical processor; empty when not collected
    // Processor package power from Windows' "Energy Meter" counters (no admin); absent when this PC has none.
    std::optional<Measured<double>> cpuPackagePowerWatts;
    int instancesExpanded = 0;                      // number of wildcard expansions performed so far (diagnostics)
};

class ISensorSources {
public:
    virtual ~ISensorSources() = default;

    // Binds the process, resolves the adapter and the disk, builds the PDH query. Never fails the capture: whatever cannot
    // be resolved is reported in the returned info and in the per-reading statuses. Never needs elevation.
    virtual SensorTargetInfo open(const SensorTarget& target) = 0;
    virtual void close() = 0;
    virtual unsigned logicalProcessorCount() = 0;

    virtual Measured<ProcessCpuTimes> processCpu() = 0;
    virtual Measured<SystemCpuTimes> systemCpu() = 0;
    virtual Measured<ProcessMemoryCounters> processMemory() = 0;
    virtual Measured<SystemMemoryCounters> systemMemory() = 0;
    virtual Measured<ProcessIoTotals> processIo() = 0;
    // Board-level NVML sample for the selected adapter. `pcieThroughput` is true only on the rare ticks that read it.
    virtual Measured<inventory::NvmlSample> gpuDevice(bool pcieThroughput) = 0;
    // One PDH collection. `reexpandInstances` asks for a fresh wildcard expansion first (instances come and go).
    virtual PdhSnapshot readPdh(bool reexpandInstances) = 0;
    // The game's threads. nullopt when the source does not collect them.
    virtual std::optional<Measured<ThreadsReading>> threads() { return std::nullopt; }
    // Called once during setup, only when threads are to be sampled: the first, costly listing happens here.
    virtual void primeThreads() {}
    // Versions and settings stored with the session.
    virtual nlohmann::json describe() const { return nlohmann::json::object(); }
};

}  // namespace ludoris::capture
