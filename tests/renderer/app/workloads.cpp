#include "workloads.h"

#include "renderer_limits.h"
#include "platform/qpc.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <utility>

namespace ludoris::renderer {

std::int64_t qpcNow() { return QpcClock::now(); }
std::int64_t qpcFrequency() { return QpcClock::frequency(); }
double ticksToMs(std::int64_t ticks) { return static_cast<double>(ticks) * 1000.0 / static_cast<double>(qpcFrequency()); }

void busySpinMs(double ms) {
    if (ms <= 0) return;
    const std::int64_t end = qpcNow() + static_cast<std::int64_t>(ms * static_cast<double>(qpcFrequency()) / 1000.0);
    volatile std::uint64_t sink = 0x9E3779B97F4A7C15ull;
    while (qpcNow() < end) {
        std::uint64_t x = sink;
        for (int i = 0; i < 256; ++i) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
        }
        sink = x;
    }
}

namespace {
std::atomic<bool> g_nameThreads{false};
}

void enableThreadNames() { g_nameThreads.store(true); }

void nameThisThread(const std::wstring& name) {
    if (g_nameThreads.load()) SetThreadDescription(GetCurrentThread(), name.c_str());
}

WaitTimer::WaitTimer() {
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (h) {
        highRes_ = true;
    } else {
        h = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    timer_.reset(h);
}

void WaitTimer::armRelative(std::int64_t ticks) {
    LARGE_INTEGER due;
    const double hundredNs = static_cast<double>(std::max<std::int64_t>(ticks, 0)) * 1.0e7 / static_cast<double>(qpcFrequency());
    due.QuadPart = -std::max<std::int64_t>(1, static_cast<std::int64_t>(hundredNs));
    SetWaitableTimer(timer_.get(), &due, 0, nullptr, nullptr, FALSE);
}

// ---- Worker threads -----------------------------------------------------------------------------------------------

struct WorkerPool::Worker {
    Worker(std::atomic<double>& load, std::size_t number) : loadMs(load) {
        stopEvent.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        thread = std::thread([this, number] {
            nameThisThread(L"ludoris-worker-" + std::to_wstring(number));
            run();
        });
    }
    ~Worker() {
        SetEvent(stopEvent.get());
        if (thread.joinable()) thread.join();
    }
    void run() {
        WaitTimer timer;
        const std::int64_t tick = static_cast<std::int64_t>(limits::kWorkerTickMs * static_cast<double>(qpcFrequency()) / 1000.0);
        std::int64_t next = qpcNow();
        while (WaitForSingleObject(stopEvent.get(), 0) != WAIT_OBJECT_0) {
            busySpinMs(loadMs.load(std::memory_order_relaxed));
            next += tick;
            const std::int64_t now = qpcNow();
            if (next < now) next = now;  // never try to catch up
            timer.armRelative(next - now);
            const HANDLE hs[2] = {stopEvent.get(), timer.handle()};
            WaitForMultipleObjects(2, hs, FALSE, INFINITE);
        }
    }
    std::atomic<double>& loadMs;
    UniqueHandle stopEvent;
    std::thread thread;
};

void WorkerPool::configure(int threads, double loadMs) {
    loadMs_.store(loadMs);
    threads = std::clamp(threads, 0, limits::kMaxWorkerThreads);
    if (loadMs <= 0) threads = 0;
    while (static_cast<int>(workers_.size()) > threads) workers_.pop_back();
    while (static_cast<int>(workers_.size()) < threads) workers_.push_back(std::make_unique<Worker>(loadMs_, workers_.size() + 1));
}

WorkerPool::WorkerPool() = default;
WorkerPool::~WorkerPool() { stop(); }
void WorkerPool::stop() { workers_.clear(); }

// ---- Wake chain ---------------------------------------------------------------------------------------------------

void WakeChain::start() {
    if (thread_.joinable()) return;
    wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));   // auto-reset: one wake-up per signal
    stop_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    thread_ = std::thread([this] {
        nameThisThread(L"ludoris-wake");
        const HANDLE hs[2] = {stop_.get(), wake_.get()};
        while (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) busySpinMs(0.05);
    });
}

void WakeChain::wake() {
    if (thread_.joinable()) SetEvent(wake_.get());
}

void WakeChain::stop() {
    if (!thread_.joinable()) return;
    SetEvent(stop_.get());
    thread_.join();
}

// ---- Memory -------------------------------------------------------------------------------------------------------

namespace {

constexpr std::size_t kMiB = 1024 * 1024;

// Commits and touches every page so the memory is really resident.
void* commitAndTouch(std::size_t bytes) {
    void* p = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p) return nullptr;
    auto* b = static_cast<unsigned char*>(p);
    for (std::size_t i = 0; i < bytes; i += 4096) b[i] = static_cast<unsigned char>(i >> 12);
    return p;
}

}  // namespace

void AllocWorker::configure(const AllocSpec& spec) {
    {
        std::scoped_lock lock(mu_);
        if (spec == spec_ && thread_.joinable()) return;
        spec_ = spec;
        ++specGeneration_;
    }
    if (spec.kind != AllocSpec::Kind::None && !thread_.joinable()) thread_ = std::jthread([this](std::stop_token st) { run(st); });
}

void AllocWorker::stop() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

void AllocWorker::run(std::stop_token st) {
    nameThisThread(L"ludoris-alloc");
    WaitTimer timer;
    constexpr double kTickS = 0.01;
    const std::int64_t tick = static_cast<std::int64_t>(kTickS * static_cast<double>(qpcFrequency()));
    std::vector<std::pair<void*, std::size_t>> held;  // retained blocks, or the churn ring
    std::uint64_t seenGeneration = 0;
    AllocSpec spec;
    std::int64_t modeStart = qpcNow();
    std::uint64_t retainedBytes = 0;
    unsigned char* arena = nullptr;
    std::size_t arenaCommitted = 0;
    const auto freeAll = [&] {
        for (auto& [p, n] : held) VirtualFree(p, 0, MEM_RELEASE);
        held.clear();
        if (arena) VirtualFree(arena, 0, MEM_RELEASE);
        arena = nullptr;
        arenaCommitted = 0;
        retainedBytes = 0;
        retained_.store(0);
    };
    std::int64_t next = qpcNow();
    while (!st.stop_requested()) {
        {
            std::scoped_lock lock(mu_);
            if (specGeneration_ != seenGeneration) {
                seenGeneration = specGeneration_;
                spec = spec_;
                freeAll();
                modeStart = qpcNow();
            }
        }
        if (spec.kind == AllocSpec::Kind::Churn) {
            const std::size_t bytes = std::max<std::size_t>(4096, static_cast<std::size_t>(spec.mbPerSec * static_cast<double>(kMiB) * kTickS));
            if (void* p = commitAndTouch(bytes)) {
                held.emplace_back(p, bytes);
                if (held.size() > 8) {
                    VirtualFree(held.front().first, 0, MEM_RELEASE);
                    held.erase(held.begin());
                }
            }
        } else if (spec.kind == AllocSpec::Kind::Retain) {
            const double elapsedS = static_cast<double>(qpcNow() - modeStart) / static_cast<double>(qpcFrequency());
            const double targetMb = std::min(spec.capMb, spec.mbPerMin * elapsedS / 60.0);
            const auto targetBytes = static_cast<std::uint64_t>(targetMb * static_cast<double>(kMiB));
            if (targetBytes > retainedBytes) {
                const std::size_t bytes = static_cast<std::size_t>(std::min<std::uint64_t>(targetBytes - retainedBytes, 16 * kMiB));
                if (bytes >= 4096) {
                    if (void* p = commitAndTouch(bytes)) {
                        held.emplace_back(p, bytes);
                        retainedBytes += bytes;
                        retained_.store(retainedBytes);
                    }
                }
            }
        } else if (spec.kind == AllocSpec::Kind::Arena) {
            // One reservation up front, then committed and touched a step at a time.
            const auto reserve = static_cast<std::size_t>(spec.reserveMb) * kMiB;
            if (!arena) arena = static_cast<unsigned char*>(VirtualAlloc(nullptr, reserve, MEM_RESERVE, PAGE_READWRITE));
            const std::size_t cap = std::min(reserve, static_cast<std::size_t>(limits::kMaxRetainCapMb) * kMiB);
            std::size_t step = static_cast<std::size_t>(spec.commitMbPerSec * static_cast<double>(kMiB) * kTickS) / 4096 * 4096;
            step = std::min(std::max<std::size_t>(step, 4096), cap - arenaCommitted);
            if (arena && step > 0 && VirtualAlloc(arena + arenaCommitted, step, MEM_COMMIT, PAGE_READWRITE)) {
                for (std::size_t i = 0; i < step; i += 4096) arena[arenaCommitted + i] = 1;
                arenaCommitted += step;
                retained_.store(arenaCommitted);
            }
        }
        next += tick;
        const std::int64_t now = qpcNow();
        if (next < now) next = now;
        std::this_thread::sleep_for(std::chrono::microseconds(static_cast<std::int64_t>((next - now) * 1.0e6 / static_cast<double>(qpcFrequency()))));
    }
    freeAll();
}

// ---- I/O bursts ---------------------------------------------------------------------------------------------------

Result<std::unique_ptr<IoBursts>> IoBursts::create(const std::filesystem::path& dir, std::uint32_t fixtureMb, std::uint64_t seed) {
    std::unique_ptr<IoBursts> io(new IoBursts());
    io->fixtureMb_ = std::clamp<std::uint32_t>(fixtureMb, 1, limits::kMaxBurstMb);
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Cli, "--io-dir is not an existing directory", dir.string());
    io->path_ = dir / (L"ludoris-renderer-io-" + std::to_wstring(GetCurrentProcessId()) + L".bin");
    // DELETE_ON_CLOSE: the fixture vanishes when the last handle closes, including when the process is terminated.
    HANDLE h = CreateFileW(io->path_.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_NO_BUFFERING | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return makeError(ErrorCode::IoError, Subsystem::Cli, "cannot create the I/O fixture", "error " + std::to_string(GetLastError()));
    io->file_.reset(h);
    io->buffer_ = VirtualAlloc(nullptr, kMiB, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);  // page aligned (>= sector size)
    if (!io->buffer_) return makeError(ErrorCode::IoError, Subsystem::Cli, "cannot allocate the I/O buffer");

    auto* words = static_cast<std::uint64_t*>(io->buffer_);
    std::uint64_t x = seed * 0x9E3779B97F4A7C15ull + 0x1234567ull;
    for (std::uint32_t mb = 0; mb < io->fixtureMb_; ++mb) {
        for (std::size_t i = 0; i < kMiB / sizeof(std::uint64_t); ++i) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            words[i] = x;
        }
        DWORD written = 0;
        if (!WriteFile(io->file_.get(), io->buffer_, static_cast<DWORD>(kMiB), &written, nullptr) || written != kMiB)
            return makeError(ErrorCode::IoError, Subsystem::Cli, "cannot write the I/O fixture", "error " + std::to_string(GetLastError()));
    }
    return io;
}

IoBursts::~IoBursts() {
    if (thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
    if (buffer_) VirtualFree(buffer_, 0, MEM_RELEASE);
    file_.reset();  // deletes the fixture
}

void IoBursts::start(const std::vector<IoBurst>& bursts, std::int64_t startQpc) {
    thread_ = std::jthread([this, bursts, startQpc](std::stop_token st) { run(st, bursts, startQpc); });
}

std::vector<IoEvent> IoBursts::drainEvents() {
    std::scoped_lock lock(mu_);
    return std::exchange(events_, {});
}

bool IoBursts::readMb(std::uint32_t mb, std::stop_token st) {
    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(file_.get(), zero, nullptr, FILE_BEGIN)) return false;
    for (std::uint32_t i = 0; i < mb && !st.stop_requested(); ++i) {
        DWORD got = 0;
        if (!ReadFile(file_.get(), buffer_, static_cast<DWORD>(kMiB), &got, nullptr) || got != kMiB) return false;
    }
    return true;
}

void IoBursts::run(std::stop_token st, std::vector<IoBurst> bursts, std::int64_t startQpc) {
    nameThisThread(L"ludoris-io");
    WaitTimer timer;
    UniqueHandle stopEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::stop_callback onStop(st, [&] { SetEvent(stopEvent.get()); });
    for (const auto& b : bursts) {
        const std::int64_t due = startQpc + static_cast<std::int64_t>(b.tS * static_cast<double>(qpcFrequency()));
        const std::int64_t now = qpcNow();
        if (due > now) {
            timer.armRelative(due - now);
            const HANDLE hs[2] = {stopEvent.get(), timer.handle()};
            if (WaitForMultipleObjects(2, hs, FALSE, INFINITE) == WAIT_OBJECT_0) return;
        }
        if (st.stop_requested()) return;
        const std::uint32_t mb = std::min(b.mb, fixtureMb_);
        const std::int64_t t0 = qpcNow();
        {
            std::scoped_lock lock(mu_);
            events_.push_back(IoEvent{true, mb, t0});
        }
        readMb(mb, st);
        const std::int64_t t1 = qpcNow();
        std::scoped_lock lock(mu_);
        events_.push_back(IoEvent{false, mb, t1});
    }
}

}  // namespace ludoris::renderer
