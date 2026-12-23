// EtwAggregator replay tests (B3.9). Every event sequence below is a hand-built SYNTHETIC fixture with known ground truth;
// none of it is a measurement. Times are in milliseconds from the session origin; the target is pid 100.
#include "etw_test_support.h"

#include <gtest/gtest.h>

#include <set>

namespace ludoris::capture::etw {
namespace {

using namespace testing;

constexpr std::uint32_t kPid = 100;

EtwAggregatorConfig baseConfig() {
    EtwAggregatorConfig c;
    c.targetPid = kPid;
    c.families.scheduler = true;
    c.families.file = true;
    c.families.disk = true;
    c.families.hardFaults = true;
    return c;
}

std::vector<EtwRow> run(EtwAggregator& agg, const std::vector<EtwEvent>& events, double endMs) {
    for (const auto& e : events) agg.ingest(e);
    return agg.finish(msToNs(endMs));
}

TEST(EtwAggregatorTest, CpuTimeIsSplitAtBinBoundaries) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    // Thread 11 runs on cpu 0 from 5 ms to 27 ms, then waits.
    const auto rows = run(agg, {cs(5, 0, 11, 0), cs(27, 0, 0, 11, kThreadStateWaiting)}, 100);
    ASSERT_NE(findRow(rows, metric::kThreadCpuMs, "tid:11", 0), nullptr);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:11", 0)->value, 5.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:11", 10)->value, 10.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:11", 20)->value, 7.0);
    EXPECT_EQ(countRows(rows, metric::kThreadCpuMs), 3u);                   // only non-empty bins
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessCpuMs, "pid:100", 10)->value, 10.0);
    // The row interval is the bin.
    const auto* mid = findRow(rows, metric::kThreadCpuMs, "tid:11", 10);
    EXPECT_EQ(mid->startNs, msToNs(10));
    EXPECT_EQ(mid->endNs, msToNs(20));
    EXPECT_EQ(mid->scope, EtwRowScope::Thread);
    // One wait (the switch out at 27 ms, state Waiting) lands in the bin of 27 ms.
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadWaitCount, "tid:11", 20)->value, 1.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 22.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.cpu_ms", "pid:100")->value, 22.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.wait_count", "tid:11")->value, 1.0);
}

TEST(EtwAggregatorTest, ThreadMigratingBetweenCpusKeepsOneTimeline) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    // cpu 0: 0-4 ms, waits; cpu 3: 6-10 ms. 8 ms of CPU in bin 0, two waits.
    const auto rows = run(agg, {cs(0, 0, 11, 0), cs(4, 0, 0, 11), cs(6, 3, 11, 0), cs(10, 3, 0, 11)}, 50);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:11", 0)->value, 8.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadWaitCount, "tid:11", 0)->value, 1.0);    // the switch at 10 ms is bin 1
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadWaitCount, "tid:11", 10)->value, 1.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 8.0);
}

TEST(EtwAggregatorTest, ReadyTimeFromReadyThreadAndPreemption) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    // Ready at 2 ms, scheduled at 7 ms: 5 ms ready in bin 0. Preempted (old state Ready) at 15 ms on cpu 1, runs again at 18 ms.
    const auto rows = run(agg, {ready(2, 11), cs(7, 1, 11, 0), cs(15, 1, 0, 11, kThreadStateReady), cs(18, 2, 11, 0), cs(20, 2, 0, 11)}, 50);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadReadyMs, "tid:11", 0)->value, 5.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadReadyMs, "tid:11", 10)->value, 3.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.ready_ms", "tid:11")->value, 8.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 8.0 + 2.0);   // 7..15 and 18..20
}

TEST(EtwAggregatorTest, ThreadStillReadyAtTheEndCountsUntilTheEnd) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    const auto rows = run(agg, {ready(2, 11)}, 12);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.ready_ms", "tid:11")->value, 10.0);
}

TEST(EtwAggregatorTest, DiskBytesAndLatencyForTargetIssuedIoOnly) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    // Kernel disk events carry the issuing thread. 2000 ticks x 100 ns = 0.2 ms; 6000 ticks = 0.6 ms: mean 0.4 ms.
    const auto rows = run(agg, {disk(3, EtwOrigin::Kernel, false, 4096, 2000, 11), disk(5, EtwOrigin::Kernel, false, 8192, 6000, 11),
                                disk(6, EtwOrigin::Kernel, false, 999999, 100, 99),      // another process's thread
                                disk(12, EtwOrigin::Kernel, true, 512, 100, 11)}, 50);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessDiskReadBytes, "pid:100", 0)->value, 12288.0);
    EXPECT_NEAR(findRow(rows, metric::kProcessDiskReadLatencyMs, "pid:100", 0)->value, 0.4, 1e-9);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessDiskWriteBytes, "pid:100", 10)->value, 512.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.disk_read_bytes", "pid:100")->value, 12288.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.disk_read_bytes", "tid:11")->value, 12288.0);
    EXPECT_EQ(agg.stats().eventsDroppedNotTarget, 1u);
}

TEST(EtwAggregatorTest, ManifestDiskEventsAreAttributedThroughTheFileObject) {
    auto cfg = baseConfig();
    cfg.ioOrigin = EtwOrigin::Manifest;
    EtwAggregator agg(cfg);
    // Tier U: the target reads file object 0xA (header pid = 100), then disk completions arrive without any thread id.
    const auto rows = run(agg, {file(1, EtwOrigin::Manifest, false, 65536, kPid, 11, 0xA, 0x1),
                                disk(2, EtwOrigin::Manifest, false, 65536, 500, 0, 0xA, 0x77),
                                disk(3, EtwOrigin::Manifest, false, 4096, 500, 0, 0xB, 0x78),          // somebody else's file
                                file(4, EtwOrigin::Manifest, false, 4096, 200, 55, 0xB, 0x2)}, 50);   // another pid: dropped
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessDiskReadBytes, "pid:100", 0)->value, 65536.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessFileIoOps, "pid:100", 0)->value, 1.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessFileReadBytes, "pid:100", 0)->value, 65536.0);
    // The thread that did the file I/O was learned from it.
    EXPECT_TRUE(agg.isTargetThread(11));
    EXPECT_FALSE(agg.isTargetThread(55));
    // No per-thread disk total exists for manifest events (they do not name the thread).
    EXPECT_EQ(findRow(rows, "etw.thread.total.disk_read_bytes", "tid:11"), nullptr);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.file_io_ops", "tid:11")->value, 1.0);
}

TEST(EtwAggregatorTest, IoFromTheOtherOriginIsOnlyCrossChecked) {
    EtwAggregator agg(baseConfig());                       // I/O origin = kernel
    agg.seedThreads({11});
    const auto rows = run(agg, {file(1, EtwOrigin::Manifest, false, 1000, kPid, 11, 0xA, 1), file(2, EtwOrigin::Kernel, false, 1000, kPid, 11, 0xA, 1)}, 50);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessFileIoOps, "pid:100", 0)->value, 1.0);   // counted once
    EXPECT_EQ(agg.stats().ioFromManifest.fileOps, 1u);
    EXPECT_EQ(agg.stats().ioFromKernel.fileOps, 1u);
}

TEST(EtwAggregatorTest, HardFaultsCountAndBytes) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    const auto rows = run(agg, {hardFault(1, 11, 4096), hardFault(2, 11, 8192), hardFault(3, 77, 4096), hardFault(15, 11, 4096)}, 50);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessHardFaults, "pid:100", 0)->value, 2.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessHardFaultBytes, "pid:100", 0)->value, 12288.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessHardFaults, "pid:100", 10)->value, 1.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.hard_faults", "pid:100")->value, 3.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.hard_faults", "tid:11")->value, 3.0);
}

TEST(EtwAggregatorTest, OtherProcessesAreDroppedAndNeverAppearInOutput) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    std::vector<EtwEvent> events = {threadStart(0, 200, 99), cs(1, 4, 99, 98), cs(3, 4, 98, 99), ready(4, 99), hardFault(5, 99, 4096),
                                    disk(6, EtwOrigin::Kernel, false, 4096, 1, 99), file(7, EtwOrigin::Kernel, false, 4096, 200, 99),
                                    cs(8, 0, 11, 0), cs(9, 0, 0, 11)};
    const auto rows = run(agg, events, 50);
    for (const auto& r : rows) {
        EXPECT_NE(r.entityId, "tid:99");
        EXPECT_NE(r.entityId, "tid:98");
        EXPECT_NE(r.entityId, "pid:200");
    }
    EXPECT_FALSE(agg.isTargetThread(99));
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 1.0);
    EXPECT_EQ(agg.stats().eventsSeen, events.size());
    EXPECT_EQ(agg.stats().eventsAccepted, 2u);                      // only the two switches of thread 11
    EXPECT_EQ(agg.stats().eventsDroppedNotTarget, events.size() - 2);
}

TEST(EtwAggregatorTest, ThreadMapFollowsStartEndAndTidReuse) {
    EtwAggregator agg(baseConfig());
    agg.ingest(threadStart(0, kPid, 11));
    EXPECT_TRUE(agg.isTargetThread(11));
    agg.ingest(threadStart(1, 200, 12));                            // another process
    EXPECT_FALSE(agg.isTargetThread(12));
    agg.ingest(threadEnd(2, kPid, 11));
    EXPECT_FALSE(agg.isTargetThread(11));
    // TID reuse: 11 becomes a thread of another process; its switches are dropped.
    agg.ingest(threadStart(3, 300, 11));
    agg.ingest(cs(4, 0, 11, 0));
    agg.ingest(cs(6, 0, 0, 11));
    // TID reuse the other way: a stale target tid that another process now owns is forgotten.
    agg.ingest(threadStart(7, kPid, 20));
    EXPECT_TRUE(agg.isTargetThread(20));
    agg.ingest(threadStart(8, 400, 20));
    EXPECT_FALSE(agg.isTargetThread(20));
    // ...and the target can create it again.
    agg.ingest(threadStart(9, kPid, 20));
    EXPECT_TRUE(agg.isTargetThread(20));
    const auto rows = agg.finish(msToNs(20));
    EXPECT_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 0.0);   // known from its first life, no CPU in the second
}

TEST(EtwAggregatorTest, ThreadEndClosesARunningInterval) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    agg.ingest(cs(2, 0, 11, 0));
    agg.ingest(threadEnd(9, kPid, 11));                              // exits while on cpu 0
    const auto rows = agg.finish(msToNs(50));
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 7.0);
}

TEST(EtwAggregatorTest, TopThreadsCapPerBinAndInTotals) {
    EtwAggregator agg(baseConfig());                                // maxThreadRows = 64
    std::vector<std::uint32_t> tids;
    for (std::uint32_t t = 1; t <= 70; ++t) tids.push_back(1000 + t);
    agg.seedThreads(tids);
    // Thread 1000+i runs i/10 ms on its own cpu inside bin 0 (so 70 distinct, increasing amounts).
    for (std::uint32_t i = 1; i <= 70; ++i) {
        agg.ingest(cs(0, i, 1000 + i, 0));
        agg.ingest(cs(i / 10.0, i, 0, 1000 + i));
    }
    const auto rows = agg.finish(msToNs(20));
    std::set<std::string> binEntities, totalEntities;
    for (const auto& r : rows) {
        if (r.metricId == metric::kThreadCpuMs) binEntities.insert(r.entityId);
        if (r.metricId == metric::kThreadTotalCpuMs) totalEntities.insert(r.entityId);
    }
    EXPECT_EQ(binEntities.size(), 64u);
    EXPECT_EQ(totalEntities.size(), 64u);
    EXPECT_EQ(binEntities.count("tid:1001"), 0u);                    // the six smallest are cut
    EXPECT_EQ(binEntities.count("tid:1006"), 0u);
    EXPECT_EQ(binEntities.count("tid:1007"), 1u);
    EXPECT_EQ(binEntities.count("tid:1070"), 1u);
    // Process rows still include every thread: sum of 0.1..7.0 ms.
    EXPECT_NEAR(findRow(rows, metric::kProcessCpuMs, "pid:100", 0)->value, 0.1 * 70 * 71 / 2, 1e-6);
}

TEST(EtwAggregatorTest, MemoryIsBounded) {
    auto cfg = baseConfig();
    cfg.maxTrackedThreads = 10;
    cfg.maxOpenBins = 8;
    cfg.maxPendingRows = 50;
    cfg.reorderSlackNs = msToNs(1000);
    EtwAggregator agg(cfg);
    for (std::uint32_t t = 1; t <= 25; ++t) agg.ingest(threadStart(0, kPid, t));
    EXPECT_EQ(agg.targetThreads().size(), 10u);
    EXPECT_EQ(agg.stats().threadCapDrops, 15u);
    // 200 bins touched without a drain: the open-bin window stays at 8 (older bins are finalized early).
    for (int i = 0; i < 200; ++i) agg.ingest(hardFault(i * 10.0 + 1, 1, 4096));
    EXPECT_GE(agg.stats().binForcedFinalizations, 190u);
    const auto rows = agg.drain();
    EXPECT_LE(rows.size(), 50u);                                    // pending rows capped, the rest counted
    EXPECT_GT(agg.stats().rowsDropped, 0u);
}

TEST(EtwAggregatorTest, OutOfOrderTimestampsWithinTheSlackLandInTheRightBins) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11, 12});
    // Per-cpu order is kept, but cpu 1's buffer is delivered after cpu 0 already reached 40 ms.
    agg.ingest(cs(30, 0, 11, 0));
    agg.ingest(cs(40, 0, 0, 11));
    agg.ingest(cs(5, 1, 12, 0));
    agg.ingest(cs(25, 1, 0, 12));
    EXPECT_TRUE(agg.drain().empty());                               // watermark 40 ms, slack 500 ms: nothing is final yet
    const auto rows = agg.finish(msToNs(100));
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:12", 0)->value, 5.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuMs, "tid:12", 20)->value, 5.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 10.0);
    EXPECT_EQ(agg.stats().eventsLate, 0u);
}

TEST(EtwAggregatorTest, EventsOlderThanTheFinalizedHorizonAreCountedAndDropped) {
    auto cfg = baseConfig();
    cfg.reorderSlackNs = msToNs(50);
    EtwAggregator agg(cfg);
    agg.seedThreads({11});
    agg.ingest(hardFault(5, 11, 4096));
    agg.ingest(hardFault(500, 11, 4096));                           // watermark 500 ms: bins before 450 ms are final
    const auto first = agg.drain();
    EXPECT_NE(findRow(first, metric::kProcessHardFaults, "pid:100", 0), nullptr);
    agg.ingest(hardFault(6, 11, 4096));                             // far too late
    EXPECT_EQ(agg.stats().eventsLate, 1u);
    const auto rest = agg.finish(msToNs(600));
    // The late fault lost its time-series row but is still part of the cumulative total.
    EXPECT_DOUBLE_EQ(findRow(rest, "etw.process.total.hard_faults", "pid:100")->value, 3.0);
    EXPECT_EQ(findRow(rest, metric::kProcessHardFaults, "pid:100", 0), nullptr);
}

// Found by the first elevated run: kernel I/O events arrive in a different session than the CPU events and can reach the
// aggregator after their bin was finalized. They used to vanish from the process totals as well, leaving the per-direction
// totals at 0 while the cross-check totals showed the bytes.
TEST(EtwAggregatorTest, LateIoAndSpansStillCountInTheCumulativeTotals) {
    auto cfg = baseConfig();
    cfg.reorderSlackNs = msToNs(50);
    EtwAggregator agg(cfg);
    agg.seedThreads({11});
    agg.ingest(hardFault(500, 11, 1));                              // watermark 500 ms: everything before 450 ms is final
    agg.drain();                                                    // finalizes the (empty) bins before 450 ms
    agg.ingest(disk(6, EtwOrigin::Kernel, false, 4096, 100, 11));   // far too late
    agg.ingest(disk(7, EtwOrigin::Kernel, true, 512, 100, 11));
    agg.ingest(cs(5, 1, 11, 0));                                    // cpu 1's buffer arrives late: thread 11 ran 5..20 ms there
    agg.ingest(cs(20, 1, 0, 11));
    const auto rows = agg.finish(msToNs(600));
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.disk_read_bytes", "pid:100")->value, 4096.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.disk_write_bytes", "pid:100")->value, 512.0);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 15.0);
    EXPECT_GE(agg.stats().eventsLate, 2u);                          // the bin rows are what was lost, and that is counted
}

TEST(EtwAggregatorTest, ASwitchOutBeforeItsSwitchInIsClampedNotNegative) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    agg.ingest(cs(20, 0, 11, 0));
    agg.ingest(cs(10, 0, 0, 11));                                   // timestamps went backwards on one cpu
    const auto rows = agg.finish(msToNs(50));
    EXPECT_EQ(agg.stats().outOfOrderClamped, 1u);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 0.0);
    for (const auto& r : rows) EXPECT_GE(r.value, 0.0);
}

TEST(EtwAggregatorTest, ALostSwitchDoesNotInventCpuTime) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11, 12});
    agg.ingest(cs(0, 0, 11, 0));
    agg.ingest(cs(10, 0, 0, 12));                                   // the switch away from 11 was lost
    const auto rows = agg.finish(msToNs(50));
    EXPECT_EQ(agg.stats().cpuStateMismatches, 1u);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11")->value, 0.0);
}

TEST(EtwAggregatorTest, LongRunningIntervalsAreCutAtTheDrainBoundaryAndCarriedOn) {
    EtwAggregator agg(baseConfig());                                 // slack 500 ms
    agg.seedThreads({11});
    agg.ingest(cs(0, 0, 11, 0));                                    // never switched out during the test
    agg.advanceWatermark(msToNs(1000));
    const auto early = agg.drain();                                 // bins before 500 ms are final
    EXPECT_EQ(countRows(early, metric::kThreadCpuMs), 50u);
    EXPECT_DOUBLE_EQ(findRow(early, metric::kThreadCpuMs, "tid:11", 490)->value, 10.0);
    const auto rest = agg.finish(msToNs(600));
    EXPECT_DOUBLE_EQ(findRow(rest, "etw.thread.total.cpu_ms", "tid:11")->value, 600.0);       // no double counting
    EXPECT_EQ(countRows(rest, metric::kThreadCpuMs), 10u);                                    // 500..600 ms
}

TEST(EtwAggregatorTest, UnavailableFamiliesProduceNoTotals) {
    EtwAggregatorConfig cfg;
    cfg.targetPid = kPid;
    cfg.ioOrigin = EtwOrigin::Manifest;
    cfg.families.file = true;                                        // Tier U with Kernel-File only
    EtwAggregator agg(cfg);
    const auto rows = run(agg, {file(1, EtwOrigin::Manifest, true, 1000, kPid, 11, 0xA, 1)}, 20);
    EXPECT_NE(findRow(rows, "etw.process.total.file_io_ops", "pid:100"), nullptr);
    EXPECT_EQ(findRow(rows, "etw.process.total.cpu_ms", "pid:100"), nullptr);
    EXPECT_EQ(findRow(rows, "etw.process.total.hard_faults", "pid:100"), nullptr);
    EXPECT_EQ(findRow(rows, "etw.process.total.disk_read_bytes", "pid:100"), nullptr);
    EXPECT_EQ(findRow(rows, "etw.thread.total.cpu_ms", "tid:11"), nullptr);
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.file_write_bytes", "pid:100")->value, 1000.0);
}

TEST(EtwAggregatorTest, DiskLatencyTotalIsAbsentWhenThereWasNoRead) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    const auto rows = run(agg, {disk(1, EtwOrigin::Kernel, true, 512, 10, 11)}, 20);
    EXPECT_EQ(findRow(rows, "etw.process.total.disk_read_latency_ms", "pid:100"), nullptr);   // missing, not 0
    EXPECT_DOUBLE_EQ(findRow(rows, "etw.process.total.disk_write_bytes", "pid:100")->value, 512.0);
}

TEST(EtwAggregatorTest, CpuSamplesAndWorkingSetSwaps) {
    auto cfg = baseConfig();
    cfg.families.sampling = true;
    cfg.families.wsSwap = true;
    EtwAggregator agg(cfg);
    agg.seedThreads({11});
    EtwEvent sample;
    sample.kind = EtwEventKind::CpuSample;
    sample.origin = EtwOrigin::Kernel;
    sample.tid = 11;
    sample.timestampNs = msToNs(1);
    EtwEvent other = sample;
    other.tid = 12;
    EtwEvent swap;
    swap.kind = EtwEventKind::WorkingSetOut;
    swap.pid = kPid;
    swap.bytes = 300;
    swap.timestampNs = msToNs(2);
    EtwEvent otherSwap = swap;
    otherSwap.pid = 5;
    const auto rows = run(agg, {sample, sample, other, swap, otherSwap}, 20);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessCpuSamples, "pid:100", 0)->value, 2.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kThreadCpuSamples, "tid:11", 0)->value, 2.0);
    EXPECT_DOUBLE_EQ(findRow(rows, metric::kProcessWsOutPages, "pid:100", 0)->value, 300.0);
    EXPECT_EQ(agg.totalCpuSamples(), 2u);
}

TEST(EtwAggregatorTest, EventsBeforeTheOriginAndAfterFinishAreIgnored) {
    EtwAggregator agg(baseConfig());
    agg.seedThreads({11});
    EtwEvent early = hardFault(-5, 11, 1);
    agg.ingest(early);
    EXPECT_EQ(agg.stats().eventsBeforeOrigin, 1u);
    (void)agg.finish(msToNs(10));
    agg.ingest(hardFault(1, 11, 1));
    EXPECT_EQ(agg.stats().eventsAfterFinish, 1u);
}

}  // namespace
}  // namespace ludoris::capture::etw
