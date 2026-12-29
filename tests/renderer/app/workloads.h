#pragma once
// Synthetic CPU, I/O and memory workloads of the test renderer (Win32 only; bounded and self-cleaning).
#include "domain/result.h"
#include "options.h"
#include "platform/win_handle.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::renderer {

std::int64_t qpcNow();
std::int64_t qpcFrequency();
double ticksToMs(std::int64_t ticks);

// Burns CPU on the calling thread for `ms` of wall time (QPC-timed).
void busySpinMs(double ms);

// --thread-names: off by default. When on, nameThisThread gives the calling thread that name.
void enableThreadNames();
void nameThisThread(const std::wstring& name);

// Waitable timer used for frame pacing and worker/io scheduling (high resolution when the OS supports it).
class WaitTimer {
public:
    WaitTimer();
    HANDLE handle() const { return timer_.get(); }
    bool highResolution() const { return highRes_; }
    // Arms the timer to fire after `ticks` QPC ticks (>= 0).
    void armRelative(std::int64_t ticks);

private:
    UniqueHandle timer_;
    bool highRes_ = false;
};

// k threads, each burning `loadMs` of every limits::kWorkerTickMs.
class WorkerPool {
public:
    WorkerPool();
    ~WorkerPool();
    void configure(int threads, double loadMs);
    void stop();

private:
    struct Worker;
    std::vector<std::unique_ptr<Worker>> workers_;
    std::atomic<double> loadMs_{0};
};

// --wake-chain: a worker that sleeps until the caller wakes it, then does a little work.
class WakeChain {
public:
    WakeChain() = default;
    ~WakeChain() { stop(); }
    void start();
    void wake();   // no-op until started
    void stop();

private:
    UniqueHandle wake_, stop_;
    std::thread thread_;
};

// Memory churn / retention / arena on its own thread.
class AllocWorker {
public:
    AllocWorker() = default;
    ~AllocWorker() { stop(); }
    void configure(const AllocSpec& spec);
    void stop();
    std::uint64_t retainedBytes() const { return retained_.load(); }

private:
    void run(std::stop_token st);
    std::mutex mu_;
    AllocSpec spec_;
    std::uint64_t specGeneration_ = 0;
    std::atomic<std::uint64_t> retained_{0};
    std::jthread thread_;
};

struct IoEvent {
    bool start = false;
    std::uint32_t mb = 0;
    std::int64_t qpc = 0;
};

// Fixture file (<= 512 MiB) in `dir`, opened FILE_FLAG_DELETE_ON_CLOSE so it disappears even if the process is killed.
// A thread performs unbuffered, sector-aligned reads of the requested sizes at the requested times.
class IoBursts {
public:
    static Result<std::unique_ptr<IoBursts>> create(const std::filesystem::path& dir, std::uint32_t fixtureMb, std::uint64_t seed);
    ~IoBursts();
    // Starts the schedule: burst times are seconds after `startQpc`.
    void start(const std::vector<IoBurst>& bursts, std::int64_t startQpc);
    // Moves finished/started events out for the main loop to turn into ground-truth markers.
    std::vector<IoEvent> drainEvents();
    const std::filesystem::path& path() const { return path_; }

private:
    IoBursts() = default;
    void run(std::stop_token st, std::vector<IoBurst> bursts, std::int64_t startQpc);
    bool readMb(std::uint32_t mb, std::stop_token st);

    std::filesystem::path path_;
    UniqueHandle file_;
    std::uint32_t fixtureMb_ = 0;
    void* buffer_ = nullptr;
    std::mutex mu_;
    std::vector<IoEvent> events_;
    std::jthread thread_;
};

}  // namespace ludoris::renderer
