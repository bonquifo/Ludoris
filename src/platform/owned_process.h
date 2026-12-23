#pragma once
// B3.3: child processes that Ludoris owns (the PresentMon console helper, the Node.js that runs REA, self-owned test
// helpers).
//
// Rules this class enforces and its callers must keep:
//  * Only helper processes are ever started through OwnedProcess. A game is never launched, and a game process is never
//    assigned to a Job Object: the kill-on-close job exists to bound the lifetime of OUR helpers, nothing else.
//  * lpApplicationName is always a full path; argv is quoted with the CommandLineToArgvW rules (see
//    quoteCommandLineArgument) so a path or argument with spaces, quotes or trailing backslashes arrives intact.
//  * The child inherits exactly three handles (NUL as stdin, the stdout pipe, the stderr pipe) through
//    PROC_THREAD_ATTRIBUTE_HANDLE_LIST. stdout is an anonymous pipe, never a file: PresentMon writes narrow text to a
//    pipe and UTF-16 to a file.
//  * The child is created suspended, assigned to a Job Object (KILL_ON_JOB_CLOSE | DIE_ON_UNHANDLED_EXCEPTION) and only
//    then resumed, so it can never run outside the job.
//  * stderr is drained by an internal thread into a ring buffer of at most 64 KiB (the tail is what matters for
//    diagnostics). stdout must be drained by the caller (pull with readStdout() or startStdoutPump()); an undrained pipe
//    eventually blocks the child.
#include "../domain/result.h"
#include "win_handle.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace ludoris {

// Quotes one argument so CommandLineToArgvW (and the MSVC CRT) parse it back to exactly `arg`.
std::wstring quoteCommandLineArgument(std::wstring_view arg);
// "<full exe path>" followed by every quoted argument. The executable path is always quoted.
std::wstring buildCommandLine(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments);
// Child console text -> UTF-8: handles UTF-16LE (with or without BOM) and strips a UTF-8 BOM. Narrow text is returned as is.
std::string decodeProcessText(std::string_view bytes);

// Keeps the most recent `capacity` bytes. Not thread-safe.
class ByteRingBuffer {
public:
    explicit ByteRingBuffer(std::size_t capacity) : data_(capacity == 0 ? 1 : capacity) {}
    void append(const char* bytes, std::size_t count);
    std::string snapshot() const;                       // oldest to newest
    std::size_t capacity() const { return data_.size(); }
    std::size_t size() const { return size_; }
    std::uint64_t totalAppended() const { return total_; }
    std::uint64_t discarded() const { return total_ - size_; }

private:
    std::vector<char> data_;
    std::size_t head_ = 0;   // index of the oldest byte
    std::size_t size_ = 0;
    std::uint64_t total_ = 0;
};

inline constexpr std::size_t kMaxStderrBytes = 64 * 1024;

struct OwnedProcessOptions {
    std::filesystem::path executable;            // full path, becomes lpApplicationName
    std::vector<std::wstring> arguments;         // argv[1..]
    std::filesystem::path workingDirectory;      // empty: inherit
    std::size_t stderrCapacity = kMaxStderrBytes;   // clamped to [1, kMaxStderrBytes]
    // When set, the child is started with CreateProcessAsUserW and this primary token (for example a restricted copy of
    // our own token). Not owned; must stay valid for the duration of start().
    HANDLE primaryToken = nullptr;
    // When set, the child gets exactly these "NAME=value" variables and nothing of ours.
    std::optional<std::vector<std::wstring>> environment;
    DWORD priorityClass = 0;                     // for example BELOW_NORMAL_PRIORITY_CLASS; 0 keeps the default
};

class OwnedProcess {
public:
    // Starts the process. Errors: InvalidArgument (relative path), NotFound (no such file), Denied, IoError.
    static Result<std::unique_ptr<OwnedProcess>> start(const OwnedProcessOptions& options);

    // Kills the job (and so the process tree), joins the helper threads and closes every handle.
    ~OwnedProcess();
    OwnedProcess(const OwnedProcess&) = delete;
    OwnedProcess& operator=(const OwnedProcess&) = delete;

    std::uint32_t pid() const { return pid_; }

    // Blocking pull of child stdout. Returns the byte count; 0 means end of stream (the child and everything in its job
    // closed the pipe). Not safe to call concurrently with startStdoutPump().
    Result<std::size_t> readStdout(void* buffer, std::size_t capacity);
    // Callback form: a dedicated thread calls onData for each chunk and onEnd once at end of stream.
    Status startStdoutPump(std::function<void(std::string_view)> onData, std::function<void()> onEnd);

    // Waits for the process to exit. Timeout error when it is still running after `timeout`.
    Result<std::uint32_t> wait(std::chrono::milliseconds timeout);
    std::optional<std::uint32_t> exitCode();
    bool running() { return !exitCode().has_value(); }

    // TerminateProcess on the helper itself.
    Status terminate(std::uint32_t exitCode = 1);
    // TerminateJobObject: the helper and everything it started.
    Status killJob(std::uint32_t exitCode = 1);

    // Most recent stderr bytes (at most the configured capacity), decoded to UTF-8, and how many older bytes were discarded.
    std::string stderrTail() const;
    // After the process has exited, waits until the stderr pipe is fully drained into the ring (true) or the timeout elapses.
    bool waitStderrDrained(std::chrono::milliseconds timeout);
    std::uint64_t stderrBytesDiscarded() const;
    std::uint64_t stderrBytesTotal() const;
    // The most memory any process of the job has committed so far; 0 if Windows will not say.
    std::uint64_t peakMemoryBytes() const;

private:
    OwnedProcess() : stderrRing_(kMaxStderrBytes) {}
    void stderrLoop();

    std::uint32_t pid_ = 0;
    UniqueHandle process_;
    UniqueHandle job_;
    UniqueHandle stdoutRead_;
    UniqueHandle stderrRead_;
    UniqueHandle stderrDone_;   // manual-reset event set when the stderr thread has read to end of stream
    std::thread stderrThread_;
    std::thread stdoutPump_;
    mutable std::mutex stderrMutex_;
    ByteRingBuffer stderrRing_;
};

}  // namespace ludoris
