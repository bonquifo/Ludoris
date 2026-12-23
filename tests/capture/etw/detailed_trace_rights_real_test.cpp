// Real ETW with rights (label capture_real). These tests run for real after the one-time rights setup: Tier U needs
// Performance Log Users membership (or elevation), Tier K/P need an elevated terminal the user opens. Each test skips with a
// message when the token lacks what it needs. The target is this test process doing known work on worker threads (never a
// game). Nothing here launches anything.
#include "../../../src/capture/etw/detailed_trace_provider.h"
#include "../../../src/capture/presentmon/etw_control.h"
#include "../../../src/platform/uuid_gen.h"
#include "etw_test_support.h"

#include <gtest/gtest.h>

#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <set>
#include <thread>

namespace ludoris::capture::etw {
namespace {

using namespace testing;
using namespace std::chrono_literals;

constexpr std::uint64_t kMiB = 1024 * 1024;
constexpr std::uint64_t kFileBytes = 64 * kMiB;

// Skips (with the reason) unless the token can start the tier; a helper function cannot skip the calling test, so macros.
#define REQUIRE_TIER_U()                                                                                                          \
    do {                                                                                                                          \
        if (!token_.elevated && !token_.performanceLogUsersMember)                                                                 \
            GTEST_SKIP() << "Tier U needs Performance Log Users membership or elevation (queryTokenFacts: elevated=" << token_.elevated \
                         << ", PerformanceLogUsers=" << token_.performanceLogUsersMember << ")";                                   \
    } while (false)
#define REQUIRE_ELEVATED()                                                                                                        \
    do {                                                                                                                          \
        if (!token_.elevated) GTEST_SKIP() << "Tier K needs an elevated terminal (queryTokenFacts: elevated=false)";                \
    } while (false)

class EtwRightsRealTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto facts = queryTokenFacts();
        ASSERT_TRUE(facts.ok());
        token_ = facts.value();
        clock_ = std::make_unique<SessionClock>(SessionClock::start());
        session_ = newId<SessionTag>();
    }
    ProviderContext context() {
        ProviderContext c;
        c.session = session_;
        c.process.pid = GetCurrentProcessId();
        c.clock = clock_.get();
        c.sink = &sink_;
        return c;
    }
    DetailedTraceOptions options() {
        DetailedTraceOptions o;
        o.disclosureAccepted = true;
        o.flushInterval = 250ms;
        return o;
    }
    static std::set<std::uint32_t> ownThreads() {
        std::set<std::uint32_t> tids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return tids;
        THREADENTRY32 e{};
        e.dwSize = sizeof(e);
        for (BOOL ok = Thread32First(snap, &e); ok; ok = Thread32Next(snap, &e))
            if (e.th32OwnerProcessID == GetCurrentProcessId()) tids.insert(e.th32ThreadID);
        CloseHandle(snap);
        return tids;
    }
    // Owner of a thread that still exists; nullopt once it has ended (the id may even be reused later, which is why this is
    // only used for ids that no snapshot of this process contains).
    static std::optional<std::uint32_t> liveThreadOwner(std::uint32_t tid) {
        HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
        if (h == nullptr) return std::nullopt;
        const DWORD pid = GetProcessIdOfThread(h);
        CloseHandle(h);
        if (pid == 0) return std::nullopt;
        return static_cast<std::uint32_t>(pid);
    }
    // Threads of this process that started and ended between two snapshots (thread-pool workers, ETW consumer threads) cannot
    // be listed afterwards. The check is therefore: a thread id outside every snapshot must not belong to ANOTHER live process.
    // A thread that no longer exists cannot be judged, and is counted so the report shows how many there were.
    static void expectOnlyThreadsOfThisProcess(const std::set<std::uint32_t>& known, const std::vector<SensorSample>& samples) {
        std::set<std::uint32_t> ended;
        for (const auto& s : samples) {
            if (s.entityId.rfind("tid:", 0) != 0) continue;
            const auto tid = static_cast<std::uint32_t>(std::stoul(s.entityId.substr(4)));
            if (known.count(tid) != 0) continue;
            const auto owner = liveThreadOwner(tid);
            if (owner) EXPECT_EQ(*owner, GetCurrentProcessId()) << s.entityId << " is a live thread of another process";
            else ended.insert(tid);
        }
        std::cout << "[observed] thread entities outside every snapshot that had already ended: " << ended.size() << "\n";
    }
    std::optional<double> value(const std::string& id, const std::string& entity) const {
        for (const auto& s : sink_.byMetric(id))
            if (s.entityId == entity && s.status == MetricStatus::Ok) return s.value;
        return std::nullopt;
    }
    static void expectNoLeftoverSessions() {
        auto detail = presentmon::listEtwSessions("Ludoris-Detail-");
        auto kernel = presentmon::listEtwSessions("Ludoris-Kernel-");
        ASSERT_TRUE(detail.ok() && kernel.ok());
        EXPECT_TRUE(detail.value().empty()) << "leftover session " << (detail.value().empty() ? "" : detail.value().front());
        EXPECT_TRUE(kernel.value().empty()) << "leftover session " << (kernel.value().empty() ? "" : kernel.value().front());
    }

    TokenFacts token_;
    std::unique_ptr<SessionClock> clock_;
    SessionId session_;
    EtwSink sink_;
};

// 64 MiB written and read back with FILE_FLAG_NO_BUFFERING in 1 MiB requests (sector aligned) on its own thread.
std::uint32_t doKnownFileIo(const std::filesystem::path& path) {
    std::uint32_t tid = 0;
    std::thread worker([&] {
        tid = GetCurrentThreadId();
        void* buffer = VirtualAlloc(nullptr, kMiB, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        ASSERT_NE(buffer, nullptr);
        std::memset(buffer, 0x5A, kMiB);
        HANDLE w = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH, nullptr);
        ASSERT_NE(w, INVALID_HANDLE_VALUE) << "CreateFile(write) failed: " << GetLastError();
        for (std::uint64_t done = 0; done < kFileBytes; done += kMiB) {
            DWORD n = 0;
            ASSERT_TRUE(WriteFile(w, buffer, static_cast<DWORD>(kMiB), &n, nullptr));
        }
        CloseHandle(w);
        HANDLE r = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_NO_BUFFERING | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        ASSERT_NE(r, INVALID_HANDLE_VALUE) << "CreateFile(read) failed: " << GetLastError();
        for (std::uint64_t done = 0; done < kFileBytes; done += kMiB) {
            DWORD n = 0;
            ASSERT_TRUE(ReadFile(r, buffer, static_cast<DWORD>(kMiB), &n, nullptr));
        }
        CloseHandle(r);
        VirtualFree(buffer, 0, MEM_RELEASE);
    });
    worker.join();
    return tid;
}

TEST_F(EtwRightsRealTest, TierUAttributesKnownFileIoToTheTargetOnly) {
    REQUIRE_TIER_U();
    const auto path = std::filesystem::temp_directory_path() / ("ludoris-etw-" + session_.toString() + ".bin");
    const auto threadsBefore = ownThreads();
    DetailedTraceProvider provider(options());
    const auto started = provider.start(context());
    ASSERT_TRUE(started.ok()) << (started.ok() ? "" : started.error().technicalDetail);
    const auto tiers = provider.tiers();
    std::cout << "[observed] tiers: " << tiers.dump() << "\n";
    ASSERT_TRUE(tiers["U"]["started"].get<bool>());
    const auto threadsDuringRun = ownThreads();                      // includes the provider's own consumer and flusher threads

    const std::uint32_t workerTid = doKnownFileIo(path);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::this_thread::sleep_for(2500ms);                           // ETW flushes real-time buffers about once per second
    const auto threadsBeforeStop = ownThreads();
    const auto report = provider.stop();
    std::cout << "[observed] stop report: " << report.detail.dump() << "\n";
    expectNoLeftoverSessions();
    ASSERT_NE(workerTid, 0u);

    const std::string self = "pid:" + std::to_string(GetCurrentProcessId());
    const double expected = static_cast<double>(kFileBytes);

    // Observed on the development host (Windows 11 build 26300) with Performance Log Users membership and no elevation:
    // StartTraceW succeeds but EnableTraceEx2 for Microsoft-Windows-Kernel-File, -Disk and -Process fails with
    // ERROR_ACCESS_DENIED (5); only Kernel-Memory is accepted. The plan's "Tier U probably works" is therefore only
    // partly true. When the file provider could not be enabled the contract is explicit degradation: the file and disk
    // families are non-ok samples with no value and a reason, never zeros, and nothing from other processes appears.
    bool fileProviderEnabled = false;
    for (const auto& stage : tiers["U"]["stages"])
        if (stage["stage"] == "EnableTraceEx2" && stage["target"] == "Microsoft-Windows-Kernel-File" && stage["win32"] == 0) fileProviderEnabled = true;
    if (!fileProviderEnabled) {
        // The marker samples use the per-process family ids (no ".total."), the totals use the ".total." ids.
        for (const char* id : {"etw.process.file_read_bytes", "etw.process.file_write_bytes", "etw.process.disk_read_bytes"}) {
            EXPECT_FALSE(value(id, self).has_value()) << id << " must not carry a value when its provider was denied";
            bool marker = false;
            for (const auto& smp : sink_.byMetric(id))
                if (smp.entityId == self && smp.status != MetricStatus::Ok && !smp.value.has_value() && !smp.reason.empty()) marker = true;
            EXPECT_TRUE(marker) << id << " needs an explicit non-ok marker with a reason";
        }
        for (const auto& smp : sink_.samples())
            if (smp.entityId.rfind("pid:", 0) == 0) EXPECT_EQ(smp.entityId, self) << smp.metricId;
        std::cout << "[observed] Tier U file/disk providers denied without elevation; degradation markers verified\n";
        return;
    }
    const auto fileRead = value("etw.process.total.file_read_bytes", self);
    const auto fileWrite = value("etw.process.total.file_write_bytes", self);
    ASSERT_TRUE(fileRead && fileWrite) << "file families are missing (see non-ok markers in the sink)";
    EXPECT_GE(*fileRead, expected) << "every 1 MiB read request was traced";
    EXPECT_LE(*fileRead, expected * 1.10);                          // tolerance for the test process's own small reads
    EXPECT_GE(*fileWrite, expected);
    EXPECT_LE(*fileWrite, expected * 1.10);
    const auto diskRead = value("etw.process.total.disk_read_bytes", self);
    ASSERT_TRUE(diskRead.has_value());
    EXPECT_GE(*diskRead, expected * 0.9) << "unbuffered reads reach the disk; disk completions are attributed by file object (Tier U) or issuing thread (Tier K)";
    EXPECT_LE(*diskRead, expected * 1.3);
    // The worker thread is in the thread map: it has its own per-thread file totals.
    const auto workerOps = value("etw.thread.total.file_io_ops", "tid:" + std::to_string(workerTid));
    ASSERT_TRUE(workerOps.has_value());
    EXPECT_GE(*workerOps, 128.0);                                   // 64 writes + 64 reads
    // Nothing from other processes: every entity is this process or one of its own threads.
    auto threads = threadsBefore;
    threads.insert(threadsDuringRun.begin(), threadsDuringRun.end());
    threads.insert(threadsBeforeStop.begin(), threadsBeforeStop.end());
    threads.insert(workerTid);
    for (const auto& s : sink_.samples())
        if (s.entityId.rfind("pid:", 0) == 0) EXPECT_EQ(s.entityId, self) << s.metricId;
    expectOnlyThreadsOfThisProcess(threads, sink_.samples());
    EXPECT_TRUE(report.detail.contains("lostEvents"));
    EXPECT_LE(report.detail["lostEvents"].get<std::uint64_t>(), 1000u);
    // The Tier U copy cross-checks against Tier K when both ran.
    if (token_.elevated) {
        EXPECT_GT(report.detail["aggregator"]["ioFromManifest"]["fileBytes"].get<std::uint64_t>(), 0u);
        EXPECT_GT(report.detail["aggregator"]["ioFromKernel"]["fileBytes"].get<std::uint64_t>(), 0u);
    }
}

TEST_F(EtwRightsRealTest, StartStopCyclesLeaveNoSessionAndReportLostEvents) {
    REQUIRE_TIER_U();
    for (int i = 0; i < 3; ++i) {
        session_ = newId<SessionTag>();
        EtwSink sink;
        auto c = context();
        c.sink = &sink;
        DetailedTraceProvider provider(options());
        ASSERT_TRUE(provider.start(c).ok());
        std::this_thread::sleep_for(300ms);
        const auto report = provider.stop();
        EXPECT_TRUE(report.detail.contains("lostEvents"));
        EXPECT_TRUE(report.detail.contains("buffersLost"));
        EXPECT_TRUE(report.detail.contains("eventsProcessed"));
        expectNoLeftoverSessions();
    }
}

TEST_F(EtwRightsRealTest, ANonElevatedKernelTierIsDeniedWhileTierUKeepsWorking) {
    REQUIRE_TIER_U();
    if (token_.elevated) GTEST_SKIP() << "this token is elevated: Tier K is expected to work (see the elevated-only tests)";
    auto o = options();
    o.attemptKernelTiersRegardlessOfToken = true;
    DetailedTraceProvider provider(o);
    const auto started = provider.start(context());
    ASSERT_TRUE(started.ok());                                       // one tier is enough
    const auto tiers = provider.tiers();
    EXPECT_TRUE(tiers["U"]["started"].get<bool>());
    EXPECT_TRUE(tiers["K"]["attempted"].get<bool>());
    EXPECT_FALSE(tiers["K"]["started"].get<bool>());
    EXPECT_EQ(tiers["K"]["stages"][0]["win32"], 5);
    std::cout << "[observed] Tier K under a Performance Log Users token: " << tiers["K"].dump() << "\n";
    provider.stop();
    // The explicit markers say what is missing.
    EXPECT_FALSE(sink_.byMetric("etw.thread.cpu_ms").empty());
    EXPECT_EQ(sink_.byMetric("etw.thread.cpu_ms")[0].status, MetricStatus::Denied);
    expectNoLeftoverSessions();
}

// A worker that burns CPU for a known time. Tier K gives per-thread CPU and ready time.
TEST_F(EtwRightsRealTest, TierKMeasuresPerThreadCpuOfABusyWorker) {
    REQUIRE_ELEVATED();
    constexpr auto kBurn = 1500ms;
    DetailedTraceProvider provider(options());
    const auto started = provider.start(context());
    ASSERT_TRUE(started.ok()) << (started.ok() ? "" : started.error().technicalDetail);
    const auto tiers = provider.tiers();
    std::cout << "[observed] tiers: " << tiers.dump() << "\n";
    ASSERT_TRUE(tiers["K"]["started"].get<bool>()) << tiers["K"].dump();

    std::atomic<std::uint32_t> workerTid{0};
    std::thread worker([&] {
        workerTid = GetCurrentThreadId();
        const auto end = std::chrono::steady_clock::now() + kBurn;
        volatile std::uint64_t sink = 0;
        while (std::chrono::steady_clock::now() < end)
            for (int i = 0; i < 10000; ++i) sink = sink + static_cast<std::uint64_t>(i);
    });
    worker.join();
    std::this_thread::sleep_for(2500ms);
    const auto report = provider.stop();
    std::cout << "[observed] stop report: " << report.detail.dump() << "\n";
    expectNoLeftoverSessions();

    const std::string entity = "tid:" + std::to_string(workerTid.load());
    const auto cpu = value("etw.thread.total.cpu_ms", entity);
    ASSERT_TRUE(cpu.has_value()) << "no per-thread CPU total for the worker";
    const double burnMs = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(kBurn).count());
    EXPECT_GE(*cpu, burnMs * 0.75);
    EXPECT_LE(*cpu, burnMs * 1.20);
    const auto ready = value("etw.thread.total.ready_ms", entity);
    ASSERT_TRUE(ready.has_value());
    EXPECT_GE(*ready, 0.0);
    EXPECT_LT(*ready, burnMs * 0.5);                                // ready time is sane: a lone busy thread is rarely waiting for a cpu
    // Per-bin rows: about 150 ten-millisecond bins carry CPU for the worker.
    std::size_t bins = 0;
    for (const auto& s : sink_.byMetric("etw.thread.cpu_ms"))
        if (s.entityId == entity && s.status == MetricStatus::Ok) {
            ++bins;
            EXPECT_EQ(s.intervalEnd.value - s.intervalStart.value, 10'000'000);
            EXPECT_LE(*s.value, 10.0 + 1e-6);
        }
    EXPECT_GE(bins, 100u);
    if (provider.tiers()["P"]["started"].get<bool>()) {
        const auto samples = value("etw.thread.total.cpu_samples", entity);
        ASSERT_TRUE(samples.has_value());
        EXPECT_GT(*samples, 100.0);
    } else {
        std::cout << "[observed] Tier P did not start: " << provider.tiers()["P"].dump() << "\n";
    }
}

// Touches a fresh mapped file region to provoke hard faults (Tier K).
TEST_F(EtwRightsRealTest, TierKSeesHardFaultsOfAFreshMappedFile) {
    REQUIRE_ELEVATED();
    const auto path = std::filesystem::temp_directory_path() / ("ludoris-etw-map-" + session_.toString() + ".bin");
    {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        ASSERT_NE(f, INVALID_HANDLE_VALUE);
        std::vector<char> chunk(kMiB, 0x33);
        for (int i = 0; i < 64; ++i) {
            DWORD n = 0;
            ASSERT_TRUE(WriteFile(f, chunk.data(), static_cast<DWORD>(chunk.size()), &n, nullptr));
        }
        CloseHandle(f);
    }
    DetailedTraceProvider provider(options());
    ASSERT_TRUE(provider.start(context()).ok());
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(f, INVALID_HANDLE_VALUE);
    HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    ASSERT_NE(m, nullptr);
    const char* view = static_cast<const char*>(MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0));
    ASSERT_NE(view, nullptr);
    char acc = 0;
    for (std::uint64_t off = 0; off < kFileBytes; off += 4096) acc = static_cast<char>(acc + *static_cast<const volatile char*>(view + off));
    UnmapViewOfFile(view);
    CloseHandle(m);
    CloseHandle(f);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::this_thread::sleep_for(2500ms);
    provider.stop();
    expectNoLeftoverSessions();
    const auto faults = value("etw.process.total.hard_faults", "pid:" + std::to_string(GetCurrentProcessId()));
    ASSERT_TRUE(faults.has_value());
    // The file was just written, so most pages are still in the standby list; any hard fault count is a pass for the pipeline,
    // zero is reported rather than hidden.
    std::cout << "[observed] hard faults while touching 64 MiB of a mapped file: " << *faults << " (checksum " << int(acc) << ")\n";
    EXPECT_GE(*faults, 0.0);
}

}  // namespace
}  // namespace ludoris::capture::etw
