#pragma once
// Runs the two file-reading commands of REA (https://github.com/morluto/rea) on the Node.js that Ludoris ships, and
// nothing else: there is no way to ask for another command. The child gets no environment of ours, may read only REA's
// folder, its work folder and the files named in the request, and may write only its work folder.
#include "../../domain/result.h"
#include "../../storage/data_root.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

namespace ludoris::inspection {

struct ReaInstall {
    std::filesystem::path home, node, script;
    std::string reaVersion, nodeVersion;
};

// The copy in <appDir>\collectors\REA, else (in a source checkout) external\rea above appDir. Checks that the versions
// and node.exe are the ones this build of Ludoris was made with.
Result<ReaInstall> discoverRea(const std::filesystem::path& appDir);

struct ManagedRequest {
    std::filesystem::path assembly;
    std::string sha256;
    std::chrono::milliseconds timeout{std::chrono::seconds(120)};
    bool withMethods = false;   // also the method list, which holds parameter types; it roughly triples the report
};
struct Il2cppRequest {
    std::filesystem::path metadata, binary;   // binary is read only when link is set
    std::string metadataSha256, binarySha256;
    bool link = false;
    std::chrono::milliseconds timeout{std::chrono::seconds(120)};
};

// How a run that reached its end went. A non-zero exit code is not an error here: REA explains itself in its output.
struct ReaRun {
    std::uint32_t exitCode = 0;
    std::uint64_t outputBytes = 0;
    std::uint64_t peakMemoryBytes = 0;
    std::string stderrTail;
};

class IReaRunner {   // tests supply their own
public:
    virtual ~IReaRunner() = default;
    using Sink = std::function<bool(std::string_view)>;   // returns false to stop
    // Errors: Canceled (also when the sink stopped the run), Timeout, LimitExceeded, Unavailable, or a launch failure.
    virtual Result<ReaRun> run(const ManagedRequest&, const Sink&, std::stop_token) = 0;
    virtual Result<ReaRun> run(const Il2cppRequest&, const Sink&, std::stop_token) = 0;
};

inline constexpr std::uint64_t kReaMaxHeapMb = 8192;
inline constexpr std::uint64_t kReaMinHeapMb = 2048;

// Half of the free memory, at most 8 GB. Unavailable when that is less than 2 GB.
Result<std::uint64_t> reaHeapMb(std::uint64_t freePhysicalBytes);

struct ReaRunnerOptions {
    std::uint64_t maxOutputBytes = 512ull << 20;
    std::uint64_t heapMb = 0;                              // 0: reaHeapMb of the memory free right now
    std::function<void(std::uint32_t pid)> onStarted;     // for tests that watch the child
};

class NodeReaRunner final : public IReaRunner {
public:
    NodeReaRunner(const storage::DataRoot& root, ReaInstall install, ReaRunnerOptions options = {})
        : root_(root), install_(std::move(install)), options_(std::move(options)) {}

    Result<ReaRun> run(const ManagedRequest& request, const Sink& sink, std::stop_token stop) override;
    Result<ReaRun> run(const Il2cppRequest& request, const Sink& sink, std::stop_token stop) override;

private:
    struct Command;
    Result<ReaRun> launch(const Command& command, const Sink& sink, std::stop_token stop);

    const storage::DataRoot& root_;
    ReaInstall install_;
    ReaRunnerOptions options_;
};

}  // namespace ludoris::inspection
