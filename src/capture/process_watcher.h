#pragma once
// B3.2: finds and verifies the target process while a capture is Armed. It never launches anything, never injects, and
// asks only for the minimal access rights. A process is bound only when its executable image is the very file the game
// profile identifies (volume serial + file id), and the open handle then pins pid + creation time for the whole session.
#include "../domain/dto/capture.h"
#include "../domain/result.h"
#include "../platform/win_handle.h"
#include "capture_events.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::capture {

struct WatchTarget {
    std::string imageBaseName;      // e.g. "game.exe"; matched case-insensitively
    std::string imageFileId;        // FileIdentity::idString() of the profile's executable
};

struct ProcessInfo {
    std::uint32_t pid = 0;
    std::int64_t creationFiletime = 0;
    std::filesystem::path imagePath;
    bool exited = false;
};

// The operating-system surface the watcher needs (tests supply a scripted implementation).
class IProcessSystem {
public:
    virtual ~IProcessSystem() = default;
    virtual std::vector<std::uint32_t> enumerate() = 0;
    // Opens with PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE. Errors: not_found (no such pid / exited), denied.
    virtual Result<ProcessInfo> inspect(std::uint32_t pid) = 0;
    // File identity string of an image on disk. Errors: not_found, denied.
    virtual Result<std::string> imageFileId(const std::filesystem::path& image) = 0;
    // Keeps the process handle open for the life of the returned object; re-verifies creation time and liveness.
    virtual Result<UniqueHandle> pin(std::uint32_t pid, std::int64_t expectedCreationFiletime) = 0;
};
std::unique_ptr<IProcessSystem> makeSystemProcessApi();

struct BoundProcess {
    ProcessIdentity identity;
    std::filesystem::path imagePath;
    UniqueHandle handle;            // SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION; wait on it for target exit
};

enum class ScanOutcome { NoMatch, Bound, Ambiguous, Denied };

struct ScanResult {
    ScanOutcome outcome = ScanOutcome::NoMatch;
    std::optional<BoundProcess> bound;
    std::vector<ProcessIdentity> candidates;      // verified matches when ambiguous
    std::vector<CaptureEvent> events;             // ambiguous_process, process_path_mismatch, process_access_denied (each once per process)
};

class ProcessWatcher {
public:
    ProcessWatcher(WatchTarget target, std::unique_ptr<IProcessSystem> system);

    // One discovery pass (the caller loops every 500 ms while Armed and honours the arm timeout).
    ScanResult scanOnce();
    // Explicit attach: the same identity check, no name filter. Errors: not_found (invalid or exited pid),
    // denied (no access, recorded once, never retried), validation_failed (not the selected program).
    Result<BoundProcess> attach(std::uint32_t pid);

private:
    Result<BoundProcess> verifyAndBind(const ProcessInfo& info);
    WatchTarget target_;
    std::unique_ptr<IProcessSystem> system_;
    std::vector<std::pair<std::uint32_t, std::int64_t>> reported_;   // (pid, creation) already reported as events
    bool reportedBefore(std::uint32_t pid, std::int64_t creation);
};

// Is the program in this very file running? Processes that may not be looked at do not count.
bool programIsRunning(const std::filesystem::path& executable, IProcessSystem& system);

// True when the process behind `handle` has exited.
bool processHasExited(HANDLE handle);

}  // namespace ludoris::capture
