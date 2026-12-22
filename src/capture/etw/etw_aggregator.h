#pragma once
// B3.9: EtwAggregator turns already-normalized ETW events of ONE target process into 10 ms bins (per-thread CPU and ready
// time, wait counts, hard faults, file/disk I/O) and per-thread totals. It makes no OS calls, keeps no raw events and drops
// every event that does not belong to the target process the moment it is seen (only a counter is incremented).
//
// Output conventions (see docs\validation\B3-detailed.md):
//  - Rows are produced only for non-empty bins. In a bin of an available family, a missing row means "no activity observed".
//  - Per-thread rows are capped per bin to the `maxThreadRows` (default 64) threads with the highest running CPU total
//    (ties: higher ready total, then lower tid). Process-level rows and totals always include every target thread.
//  - Memory is bounded: open bins (maxOpenBins), tracked threads (maxTrackedThreads), per-CPU states (maxCpus),
//    attribution caches (maxFileObjects) and the pending row queue (maxPendingRows). Overflow drops and counts.
#include "etw_events.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ludoris::capture::etw {

namespace metric {
inline constexpr const char* kThreadCpuMs = "etw.thread.cpu_ms";
inline constexpr const char* kThreadReadyMs = "etw.thread.ready_ms";
inline constexpr const char* kThreadWaitCount = "etw.thread.wait_count";
inline constexpr const char* kThreadCpuSamples = "etw.thread.cpu_samples";
inline constexpr const char* kThreadTotalCpuMs = "etw.thread.total.cpu_ms";
inline constexpr const char* kThreadTotalReadyMs = "etw.thread.total.ready_ms";
inline constexpr const char* kThreadTotalWaitCount = "etw.thread.total.wait_count";
inline constexpr const char* kThreadTotalFileIoOps = "etw.thread.total.file_io_ops";
inline constexpr const char* kThreadTotalDiskReadBytes = "etw.thread.total.disk_read_bytes";
inline constexpr const char* kThreadTotalHardFaults = "etw.thread.total.hard_faults";
inline constexpr const char* kThreadTotalCpuSamples = "etw.thread.total.cpu_samples";
inline constexpr const char* kProcessCpuMs = "etw.process.cpu_ms";
inline constexpr const char* kProcessReadyMs = "etw.process.ready_ms";
inline constexpr const char* kProcessWaitCount = "etw.process.wait_count";
inline constexpr const char* kProcessCpuSamples = "etw.process.cpu_samples";
inline constexpr const char* kProcessDiskReadBytes = "etw.process.disk_read_bytes";
inline constexpr const char* kProcessDiskWriteBytes = "etw.process.disk_write_bytes";
inline constexpr const char* kProcessDiskReadLatencyMs = "etw.process.disk_read_latency_ms";   // mean per bin
inline constexpr const char* kProcessFileIoOps = "etw.process.file_io_ops";
inline constexpr const char* kProcessFileReadBytes = "etw.process.file_read_bytes";
inline constexpr const char* kProcessFileWriteBytes = "etw.process.file_write_bytes";
inline constexpr const char* kProcessHardFaults = "etw.process.hard_faults";
inline constexpr const char* kProcessHardFaultBytes = "etw.process.hard_fault_bytes";
inline constexpr const char* kProcessWsOutPages = "etw.process.ws_swap_out_pages";
inline constexpr const char* kCpuSampling = "etw.cpu_sampling";
// Totals over the whole run, process scope (the same ids as the per-bin rows with a "total." infix).
inline constexpr const char* kProcessTotalPrefix = "etw.process.total.";
}  // namespace metric

// Which metric families the running tiers can feed. Totals rows are emitted (zero included) only for available families.
struct EtwFamilies {
    bool scheduler = false;    // CPU, ready, waits (Tier K)
    bool file = false;         // file I/O operations (Tier U Kernel-File or Tier K)
    bool disk = false;         // disk I/O (Tier U Kernel-Disk or Tier K)
    bool hardFaults = false;   // Tier K
    bool sampling = false;     // Tier P
    bool wsSwap = false;       // Tier U Kernel-Memory
};

struct EtwAggregatorConfig {
    std::uint32_t targetPid = 0;
    std::int64_t originNs = 0;                    // start of the first interval reported by the totals rows
    std::int64_t binNs = 10'000'000;              // 10 ms
    std::int64_t reorderSlackNs = 500'000'000;    // bins are finalized this long after the newest timestamp seen
    std::size_t maxThreadRows = 64;
    std::size_t maxTrackedThreads = 4096;
    std::size_t maxOpenBins = 4096;
    std::size_t maxCpus = 1024;
    std::size_t maxFileObjects = 4096;
    std::size_t maxPendingRows = 200'000;
    EtwOrigin ioOrigin = EtwOrigin::Kernel;       // which origin feeds the I/O families (the other is only cross-checked)
    std::int64_t responseTimeTickNs = 100;        // unit of DiskIo HighResResponseTime
    EtwFamilies families;
};

enum class EtwRowScope { Thread, Process };

struct EtwRow {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    EtwRowScope scope = EtwRowScope::Process;
    std::string metricId;
    std::string entityId;     // "tid:<n>" or "pid:<n>"
    std::string unit;
    double value = 0;
};

struct EtwIoTotals {
    std::uint64_t fileOps = 0;
    std::uint64_t fileBytes = 0;
    std::uint64_t diskReadBytes = 0;
    std::uint64_t diskWriteBytes = 0;
};

struct EtwAggregatorStats {
    std::uint64_t eventsSeen = 0;
    std::uint64_t eventsAccepted = 0;
    std::uint64_t eventsDroppedNotTarget = 0;    // counted only; nothing about them is kept
    std::uint64_t eventsLate = 0;                // older than the finalized horizon
    std::uint64_t eventsBeforeOrigin = 0;
    std::uint64_t outOfOrderClamped = 0;         // an interval end earlier than its start (length 0)
    std::uint64_t cpuStateMismatches = 0;        // a context switch whose old thread did not match the CPU's recorded thread
    std::uint64_t threadCapDrops = 0;
    std::uint64_t cpuCapDrops = 0;
    std::uint64_t binForcedFinalizations = 0;
    std::uint64_t rowsDropped = 0;
    std::uint64_t rowsProduced = 0;
    std::uint64_t eventsAfterFinish = 0;
    EtwIoTotals ioFromManifest;                  // I/O seen from each origin (target only): cross-check of Tier U vs Tier K
    EtwIoTotals ioFromKernel;
};

class EtwAggregator {
public:
    explicit EtwAggregator(EtwAggregatorConfig config);

    // Threads of the target known when the trace started (e.g. a thread snapshot taken after the sessions are enabled).
    void seedThreads(const std::vector<std::uint32_t>& tids);
    void ingest(const EtwEvent& event);
    // Raises the time watermark (monotonic) without an event, so quiet periods still flush.
    void advanceWatermark(std::int64_t ns);
    // Rows of bins that are now final. Running CPU/ready intervals are cut at the boundary and carried on.
    std::vector<EtwRow> drain();
    // Closes every running interval at endNs, finalizes all bins and appends the totals rows. Further events are ignored.
    std::vector<EtwRow> finish(std::int64_t endNs);

    const EtwAggregatorStats& stats() const { return stats_; }
    std::vector<std::uint32_t> targetThreads() const;
    bool isTargetThread(std::uint32_t tid) const { return tids_.count(tid) != 0; }
    std::uint64_t totalCpuSamples() const { return processTotals_.samples; }

private:
    struct ThreadBin {
        std::int64_t cpuNs = 0;
        std::int64_t readyNs = 0;
        std::uint32_t waits = 0;
        std::uint32_t samples = 0;
    };
    struct Bin {
        std::unordered_map<std::uint32_t, ThreadBin> threads;
        std::int64_t cpuNs = 0, readyNs = 0;
        std::uint32_t waits = 0, samples = 0;
        std::uint64_t diskReadBytes = 0, diskWriteBytes = 0;
        std::uint32_t diskReadOps = 0, diskWriteOps = 0;
        std::int64_t diskReadLatencyNs = 0;
        std::uint32_t fileOps = 0;
        std::uint64_t fileReadBytes = 0, fileWriteBytes = 0;
        std::uint32_t hardFaults = 0;
        std::uint64_t hardFaultBytes = 0;
        std::uint64_t wsOutPages = 0;
        std::uint32_t wsOutEvents = 0;
    };
    struct ThreadTotals {
        std::int64_t cpuNs = 0, readyNs = 0;
        std::uint64_t waits = 0, samples = 0, fileOps = 0, diskReadBytes = 0, hardFaults = 0;
    };
    struct ProcessTotals {
        std::int64_t cpuNs = 0, readyNs = 0;
        std::uint64_t waits = 0, samples = 0, diskReadBytes = 0, diskWriteBytes = 0, diskReadOps = 0, fileOps = 0,
                      fileReadBytes = 0, fileWriteBytes = 0, hardFaults = 0, hardFaultBytes = 0, wsOutPages = 0;
        std::int64_t diskReadLatencyNs = 0;
    };
    struct RunState {
        std::uint32_t tid = 0;
        std::int64_t since = 0;
    };
    class BoundedSet {
    public:
        explicit BoundedSet(std::size_t cap) : cap_(cap) {}
        void insert(std::uint64_t v);
        bool contains(std::uint64_t v) const { return set_.count(v) != 0; }
        void setCapacity(std::size_t cap) { cap_ = cap; }
    private:
        std::size_t cap_;
        std::unordered_set<std::uint64_t> set_;
        std::deque<std::uint64_t> order_;
    };

    enum class Span { Cpu, Ready };

    static std::int64_t floorDiv(std::int64_t a, std::int64_t b);
    Bin& binAt(std::int64_t index);
    void addSpan(Span kind, std::uint32_t tid, std::int64_t start, std::int64_t end);
    ThreadBin* threadBin(std::int64_t ts, std::uint32_t tid, Bin** binOut);
    bool addThread(std::uint32_t tid);
    void removeThread(std::uint32_t tid, std::int64_t ts);
    bool admit(std::int64_t ts);
    void onContextSwitch(const EtwEvent& e);
    void onIo(const EtwEvent& e);
    void flushRunning(std::int64_t upTo);
    void finalizeBefore(std::int64_t binIndexExclusive);
    void finalizeBin(std::int64_t index, const Bin& bin);
    void emit(EtwRow row);
    std::string pidEntity() const;

    EtwAggregatorConfig cfg_;
    EtwAggregatorStats stats_;
    std::unordered_set<std::uint32_t> tids_;
    std::unordered_map<std::uint32_t, ThreadTotals> threadTotals_;
    ProcessTotals processTotals_;
    std::unordered_map<std::uint32_t, RunState> running_;      // cpu -> target thread running there
    std::unordered_map<std::uint32_t, std::int64_t> readySince_;
    BoundedSet fileObjects_;
    BoundedSet irps_;
    std::map<std::int64_t, Bin> bins_;
    std::vector<EtwRow> out_;
    std::int64_t watermark_ = INT64_MIN;
    std::int64_t horizon_ = INT64_MIN;     // everything before this is final
    bool finished_ = false;
};

}  // namespace ludoris::capture::etw
