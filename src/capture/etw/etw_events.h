#pragma once
// B3.9: the normalized, already-filtered view of an ETW event that the aggregator consumes. Pure data (no OS calls) so the
// aggregation can be replayed from hand-built sequences. Raw event payloads are never kept: the decoder copies only these
// few fields and the record is dropped. A name (a library, a thread, an opened file) is reduced further by the collector:
// a base name or a location category is kept, never a full path.
#include <cstdint>
#include <string>

namespace ludoris::capture::etw {

enum class EtwOrigin : std::uint8_t {
    Manifest,   // Tier U: manifest providers (Kernel-File, Kernel-Disk, Kernel-Process, Kernel-Memory)
    Kernel,     // Tier K/P: classic kernel (system logger) events
};

enum class EtwEventKind : std::uint8_t {
    ThreadStart,     // pid, tid
    ThreadEnd,       // pid, tid
    ProcessEnd,      // pid
    ContextSwitch,   // cpu, tid = new thread, tid2 = old thread, state = old thread state
    ReadyThread,     // tid = the thread that became ready, tid2 = the thread that woke it
    DiskIo,          // write, bytes, latencyTicks, tid (0 = not reported), fileObject, irp
    FileIo,          // write, bytes, pid (issuing process), tid, fileObject, irp
    HardFault,       // tid, bytes
    CpuSample,       // tid, address = instruction pointer
    WorkingSetOut,   // pid, pages
    ImageLoad,       // pid, address = base, bytes = image size, name = file path (also the rundown of loaded images)
    ImageUnload,     // pid, address = base
    VirtualAlloc,    // pid, tid, address, bytes = region size, flags = MEM_RESERVE | MEM_COMMIT | MEM_DECOMMIT | MEM_RELEASE
    ThreadName,      // pid, tid, name
    FileCreate,      // pid, tid, fileObject, options = create options, name = opened path
};

// KTHREAD_STATE values of the old thread in a context switch.
inline constexpr std::uint8_t kThreadStateReady = 1;
inline constexpr std::uint8_t kThreadStateWaiting = 5;
inline constexpr std::uint8_t kThreadStateDeferredReady = 7;
inline constexpr std::uint8_t kThreadStateUnknown = 0xFF;

struct EtwEvent {
    EtwEventKind kind = EtwEventKind::ThreadStart;
    EtwOrigin origin = EtwOrigin::Manifest;
    std::int64_t timestampNs = 0;        // nanoseconds since the session origin (QPC-derived)
    std::uint32_t pid = 0;
    std::uint32_t tid = 0;
    std::uint32_t tid2 = 0;
    std::uint32_t cpu = 0;
    std::uint64_t bytes = 0;             // bytes, or pages for WorkingSetOut
    std::uint64_t latencyTicks = 0;      // DiskIo HighResResponseTime in provider ticks
    std::uint64_t fileObject = 0;
    std::uint64_t irp = 0;
    std::uint64_t address = 0;           // image base, allocation base, thread start address or instruction pointer
    std::uint32_t flags = 0;             // VirtualAlloc flags
    std::uint32_t options = 0;           // FileCreate create options
    std::uint8_t state = kThreadStateUnknown;
    bool write = false;
    std::wstring name;                   // ImageLoad, ThreadName, ThreadStart and FileCreate only
};

}  // namespace ludoris::capture::etw
