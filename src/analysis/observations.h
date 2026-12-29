#pragma once
// What a recording observed besides frames and sensor values: the game's threads, the screen it was on, how its frames
// were presented and how the driver's shader caches changed, and, from a detailed trace, the libraries it loaded, where its
// processor samples landed, its memory requests, which threads woke which and what kinds of files it used. Read from
// session_facts and stream_present_modes.
#include "../domain/dto/capture.h"
#include "../storage/repositories.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct ThreadObservation {
    int number = 0;                        // order of first appearance in the recording
    std::uint32_t tid = 0;
    std::string name;                      // empty when the thread has none
    double firstSeconds = 0;
    std::optional<double> lastSeconds;
    std::optional<double> cpuSeconds;      // while it was watched
    std::optional<double> peakCores;
};

struct DisplayObservation {
    double atSeconds = 0;
    int width = 0;
    int height = 0;
    double refreshHz = 0;
    std::optional<bool> hdr;
    std::optional<double> maxRefreshHz;
};

// The most common way the frames of one stream were presented.
struct PresentationSummary {
    PresentModeKind mode = PresentModeKind::Unknown;
    double share = 0;                      // of the frames that reported a mode
    std::optional<int> syncInterval;       // the most common one
    std::optional<bool> allowsTearing;
    std::optional<std::uint32_t> flags;
};

// --- detailed trace only ---------------------------------------------------------------------------------------------
struct ModuleObservation {
    std::string name;                      // file name, lower case
    std::string role;                      // module_roles.json, or game | game_library | windows | other
    double atSeconds = 0;
    bool inGameFolder = false;
    bool atStart = false;                  // already loaded when the trace began
};

struct RoleShare {
    std::string role;                      // a module role, or kernel | unresolved
    double share = 0;
};
struct ModuleShare {
    std::string name, role;
    double share = 0;
};
struct FunctionShare {
    std::uint32_t rva = 0;                 // where the function starts inside the game's program file
    double share = 0;
};
struct CpuSampleSummary {
    std::int64_t total = 0;
    double gameShare = 0;                  // in the game's own program file
    std::vector<RoleShare> roles;
    std::vector<ModuleShare> modules;
    std::vector<FunctionShare> functions;
    std::string codeFile;                  // which build of the file those offsets are in (inspection::gamecode::codeFileKey)
};

struct SizeShare {
    std::int64_t upToBytes = 0;
    double share = 0;
};
struct AllocationSummary {
    double reservePerSecond = 0, commitPerSecond = 0, releasePerSecond = 0;
    double reservedBytes = 0, committedBytes = 0;      // over the trace; allocations made before it are not included
    std::vector<SizeShare> sizes;
    int distinctThreads = 0;
};

struct WakePair {
    std::string from, to;                  // thread names, or "thread <n>"
    double perSecond = 0;
    double share = 0;                      // of all wake-ups of the game's threads
};

struct TracedThread {
    std::uint32_t tid = 0;
    std::string name, module;              // module: the library its start address is in; either may be empty
    int coreGroup = 0;                     // the group it ran on most
    std::int64_t groupMoves = 0;
    double cpuMs = 0;
};

struct FileCategoryTotals {
    std::string category;                  // shader_cache | game | temp | user_data | system | other | unknown
    double readBytes = 0, writeBytes = 0;
    std::int64_t reads = 0;
};

struct GpuPaging {
    std::string status;                    // ok | unsupported
    std::optional<double> bytes;
    std::string reason;
};

struct Observations {
    std::vector<ThreadObservation> threads;
    bool threadsSampled = false;
    std::string threadSamplingNote;        // why threads were not sampled; empty when they were or nothing is known
    std::optional<int> peakThreadCount;
    std::vector<DisplayObservation> displays;
    std::optional<PresentationSummary> presentation;
    std::optional<double> shaderCacheBytesGrown;       // end minus start, over the caches measured both times
    std::optional<std::int64_t> shaderCacheFilesAdded;
    // Detailed trace. moduleStatus is empty when the recording has none; "partial" lists only later loads.
    std::string moduleStatus;              // ok | partial | unavailable
    std::string moduleNote;
    std::optional<int> modulesLoaded, modulesUnrecognized;
    std::vector<ModuleObservation> modules;
    std::optional<CpuSampleSummary> cpuSamples;
    std::optional<AllocationSummary> allocations;
    std::vector<WakePair> wakePairs;
    std::vector<TracedThread> tracedThreads;
    std::optional<int> coreGroups;
    std::vector<FileCategoryTotals> fileCategories;
    std::optional<double> unbufferedShare;
    std::optional<GpuPaging> gpuPaging;
    std::vector<storage::FactRow> facts;   // every fact of the session, for readers of other kinds
};

// `streamSid` chooses the stream whose presentation is summarised; absent: none.
Result<Observations> loadObservations(storage::Connection& db, const SessionId& session, std::optional<std::int64_t> streamSid);

// "in exclusive full screen" and the like; empty when the mode is unknown.
std::string windowModeText(PresentModeKind mode);
// VSync as the sync interval suggests it; nullopt when not reported.
std::optional<bool> vsyncOf(const PresentationSummary& p);

}  // namespace ludoris::analysis
