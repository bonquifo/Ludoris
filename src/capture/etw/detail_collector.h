#pragma once
// What a detailed trace learns besides timing, for ONE target process: the libraries it loaded and what they are for,
// where CPU samples landed, how it reserves and commits memory, which of its threads wake which, and what kinds of files
// it reads and writes. Pure: no OS calls, so it can be replayed from hand-built events. A full path is looked at only to
// pick a base name or a location category and is then dropped; no address outlives the recording except function offsets
// inside the game's own program file. Every table is bounded.
#include "../../inspection/pe_parser.h"
#include "etw_aggregator.h"
#include "module_roles.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ludoris::capture::etw {

namespace metric {
inline constexpr const char* kProcessAllocReserveBytes = "etw.process.alloc_reserve_bytes";
inline constexpr const char* kProcessAllocCommitBytes = "etw.process.alloc_commit_bytes";
inline constexpr const char* kProcessAllocReleaseBytes = "etw.process.alloc_release_bytes";
inline constexpr const char* kProcessAllocOps = "etw.process.alloc_ops";
inline constexpr const char* kProcessShaderCacheWriteBytes = "etw.process.shader_cache_write_bytes";
}  // namespace metric

struct DetailConfig {
    std::uint32_t targetPid = 0;
    std::int64_t originNs = 0;                  // when the trace started
    std::int64_t binNs = 10'000'000;
    std::int64_t reorderSlackNs = 500'000'000;
    std::wstring gameExecutable;                // tells the game's own image and folder apart
    std::vector<int> cpuGroups;                 // logical processor -> cores sharing one level-3 cache
    // Which origin feeds images and files (the other would count them twice).
    EtwOrigin imageOrigin = EtwOrigin::Manifest;
    EtwOrigin fileOrigin = EtwOrigin::Manifest;
    // What the running sessions can observe.
    bool images = false;
    std::string imagesNote;                     // why they cannot, when they cannot
    bool allocations = false;
    bool files = false;
    bool scheduler = false;
    bool sampling = false;
    // Bounds.
    std::size_t maxModules = 2048;
    std::size_t maxThreads = 8192;
    std::size_t maxSampleAddresses = 65536;
    std::size_t maxFileObjects = 16384;
    std::size_t maxWakePairs = 8192;
    std::size_t maxRows = 100'000;
};

// The .pdata ranges of the game's program file; empty when they cannot be read.
using FunctionRangesSource = std::function<std::vector<inspection::PeFunctionRange>()>;
// Fact kind and value, each value small enough to be stored whole.
using DetailFacts = std::vector<std::pair<std::string, nlohmann::json>>;

class DetailCollector {
public:
    explicit DetailCollector(DetailConfig config, const ModuleRoles& roles = ModuleRoles::embedded());

    void seedThreads(const std::vector<std::uint32_t>& tids);
    void ingest(const EtwEvent& event);
    // Rows of bins older than the watermark by the reorder slack.
    std::vector<EtwRow> drain(std::int64_t watermarkNs);
    // Every remaining row. Further events are ignored.
    std::vector<EtwRow> finish(std::int64_t endNs);
    // Call once, after finish().
    DetailFacts facts(std::int64_t endNs, const FunctionRangesSource& functions) const;
    // The file, in the game's program folder, whose function table those ranges come from; empty before it was seen.
    std::string codeModuleName() const { return codeModule_ < modules_.size() ? modules_[codeModule_].name : std::string(); }

private:
    struct Module {
        std::string name, role;
        double atSeconds = 0;
        bool inGameFolder = false, atStart = false;
    };
    struct Range {
        std::uint64_t end = 0;
        std::size_t module = 0;
    };
    struct Thread {
        std::uint32_t tid = 0;
        std::uint64_t startAddress = 0;
        std::string name;
        std::vector<std::int64_t> groupNs;
        int lastGroup = -1;
        std::uint64_t moves = 0;
    };
    struct FileInfo {
        int category = 0;
        bool unbuffered = false;
    };
    struct Category {
        std::uint64_t readBytes = 0, writeBytes = 0, reads = 0;
    };
    struct Bin {
        std::uint64_t reserve = 0, commit = 0, release = 0, ops = 0, cacheWrite = 0;
    };

    void onImage(const EtwEvent& e);
    void onSample(const EtwEvent& e);
    void onSwitch(const EtwEvent& e);
    void onAlloc(const EtwEvent& e);
    void onFile(const EtwEvent& e);
    Thread* thread(std::uint32_t tid);                 // the live thread with this id; nullptr when not the target's
    std::size_t addThread(std::uint32_t tid);          // index, or npos when the table is full
    void charge(std::size_t index, std::uint32_t cpu, std::int64_t ns);
    int groupOf(std::uint32_t cpu) const;
    const Range* rangeOf(std::uint64_t address) const;
    Bin* binAt(std::int64_t ts);
    void emitBins(std::int64_t beforeIndex, std::vector<EtwRow>& out);

    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    static constexpr int kSizeBuckets = 20;            // powers of two from 4 KiB to 2 GiB
    static constexpr int kCategories = 7;

    DetailConfig cfg_;
    const ModuleRoles& roles_;
    std::wstring exePath_, gameFolder_, engineFolder_;

    std::vector<Module> modules_;
    std::unordered_map<std::string, std::size_t> moduleByName_;
    std::map<std::uint64_t, Range> ranges_;                       // loaded now, by base
    std::vector<std::pair<std::uint64_t, Range>> unloaded_;
    std::size_t gameModule_ = kNone;
    std::size_t codeModule_ = kNone;   // holds the game's own code: its program, or GameAssembly.dll beside it

    std::vector<Thread> threads_;
    std::unordered_map<std::uint32_t, std::size_t> liveThreads_;
    std::unordered_map<std::uint32_t, std::pair<std::size_t, std::int64_t>> running_;   // cpu -> thread, since
    std::map<std::pair<std::size_t, std::size_t>, std::uint64_t> wakePairs_;            // (waker, woken)
    std::uint64_t wakes_ = 0;

    std::uint64_t samples_ = 0, kernelSamples_ = 0, unresolvedOverflow_ = 0;
    std::unordered_map<std::size_t, std::uint64_t> moduleSamples_;
    std::unordered_map<std::uint64_t, std::uint64_t> unresolved_;                       // address -> samples
    std::unordered_map<std::uint32_t, std::uint64_t> gameRvas_;                         // offset in the game's image

    std::uint64_t reserveOps_ = 0, commitOps_ = 0, releaseOps_ = 0, reservedBytes_ = 0, committedBytes_ = 0;
    std::uint64_t sizes_[kSizeBuckets] = {};
    std::unordered_set<std::uint32_t> allocThreads_;

    std::unordered_map<std::uint64_t, FileInfo> fileObjects_;
    std::deque<std::uint64_t> fileOrder_;
    Category categories_[kCategories];
    std::uint64_t unbufferedBytes_ = 0;

    std::map<std::int64_t, Bin> bins_;
    std::int64_t horizon_ = INT64_MIN;
    std::size_t rows_ = 0;
    bool finished_ = false;
};

}  // namespace ludoris::capture::etw
