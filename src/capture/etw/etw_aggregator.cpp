#include "etw_aggregator.h"

#include <algorithm>

namespace ludoris::capture::etw {

namespace {

constexpr double kNsPerMs = 1'000'000.0;

std::string tidEntity(std::uint32_t tid) { return "tid:" + std::to_string(tid); }

}  // namespace

void EtwAggregator::BoundedSet::insert(std::uint64_t v) {
    if (v == 0 || !set_.insert(v).second) return;
    order_.push_back(v);
    while (order_.size() > cap_) {
        set_.erase(order_.front());
        order_.pop_front();
    }
}

EtwAggregator::EtwAggregator(EtwAggregatorConfig config)
    : cfg_(std::move(config)), fileObjects_(cfg_.maxFileObjects), irps_(cfg_.maxFileObjects) {
    if (cfg_.binNs <= 0) cfg_.binNs = 10'000'000;
    if (cfg_.reorderSlackNs < 0) cfg_.reorderSlackNs = 0;
}

std::int64_t EtwAggregator::floorDiv(std::int64_t a, std::int64_t b) {
    std::int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

std::string EtwAggregator::pidEntity() const { return "pid:" + std::to_string(cfg_.targetPid); }

void EtwAggregator::seedThreads(const std::vector<std::uint32_t>& tids) {
    for (const auto tid : tids)
        if (tid != 0) addThread(tid);
}

std::vector<std::uint32_t> EtwAggregator::targetThreads() const {
    std::vector<std::uint32_t> v(tids_.begin(), tids_.end());
    std::sort(v.begin(), v.end());
    return v;
}

bool EtwAggregator::addThread(std::uint32_t tid) {
    if (tids_.count(tid) != 0) return true;
    if (threadTotals_.find(tid) == threadTotals_.end() && threadTotals_.size() >= cfg_.maxTrackedThreads) {
        ++stats_.threadCapDrops;
        return false;
    }
    threadTotals_.try_emplace(tid);
    tids_.insert(tid);
    return true;
}

void EtwAggregator::removeThread(std::uint32_t tid, std::int64_t ts) {
    for (auto it = running_.begin(); it != running_.end();) {
        if (it->second.tid == tid) {
            addSpan(Span::Cpu, tid, it->second.since, ts);
            it = running_.erase(it);
        } else {
            ++it;
        }
    }
    if (const auto r = readySince_.find(tid); r != readySince_.end()) {
        addSpan(Span::Ready, tid, r->second, ts);
        readySince_.erase(r);
    }
    tids_.erase(tid);
}

EtwAggregator::Bin& EtwAggregator::binAt(std::int64_t index) {
    auto it = bins_.find(index);
    if (it != bins_.end()) return it->second;
    while (bins_.size() >= cfg_.maxOpenBins && !bins_.empty() && bins_.begin()->first < index) {
        const auto oldest = bins_.begin();
        finalizeBin(oldest->first, oldest->second);
        horizon_ = std::max(horizon_, (oldest->first + 1) * cfg_.binNs);
        bins_.erase(oldest);
        ++stats_.binForcedFinalizations;
    }
    return bins_[index];
}

void EtwAggregator::addSpan(Span kind, std::uint32_t tid, std::int64_t start, std::int64_t end) {
    if (end < start) {
        ++stats_.outOfOrderClamped;
        return;
    }
    // Cumulative totals take the whole span. Only the time-series bins are clipped at the horizon: a span (or part of one)
    // that was delivered after its bin was finalized loses its row, never its share of the totals.
    auto& totals = threadTotals_[tid];
    if (end > start) {
        if (kind == Span::Cpu) {
            totals.cpuNs += end - start;
            processTotals_.cpuNs += end - start;
        } else {
            totals.readyNs += end - start;
            processTotals_.readyNs += end - start;
        }
    }
    if (horizon_ != INT64_MIN && start < horizon_) start = horizon_;
    if (end <= start) {
        if (horizon_ != INT64_MIN && end < horizon_) ++stats_.eventsLate;
        return;
    }
    for (std::int64_t idx = floorDiv(start, cfg_.binNs), last = floorDiv(end - 1, cfg_.binNs); idx <= last; ++idx) {
        const std::int64_t binStart = idx * cfg_.binNs;
        const std::int64_t overlap = std::min(end, binStart + cfg_.binNs) - std::max(start, binStart);
        if (overlap <= 0) continue;
        Bin& bin = binAt(idx);
        auto& tb = bin.threads[tid];
        if (kind == Span::Cpu) {
            tb.cpuNs += overlap;
            bin.cpuNs += overlap;
        } else {
            tb.readyNs += overlap;
            bin.readyNs += overlap;
        }
    }
}

EtwAggregator::ThreadBin* EtwAggregator::threadBin(std::int64_t ts, std::uint32_t tid, Bin** binOut) {
    if (horizon_ != INT64_MIN && ts < horizon_) {
        ++stats_.eventsLate;
        return nullptr;
    }
    Bin& bin = binAt(floorDiv(ts, cfg_.binNs));
    if (binOut) *binOut = &bin;
    return &bin.threads[tid];
}

void EtwAggregator::advanceWatermark(std::int64_t ns) {
    if (ns > watermark_) watermark_ = ns;
}

void EtwAggregator::ingest(const EtwEvent& e) {
    ++stats_.eventsSeen;
    if (finished_) {
        ++stats_.eventsAfterFinish;
        return;
    }
    if (e.timestampNs < 0) {
        ++stats_.eventsBeforeOrigin;
        return;
    }
    advanceWatermark(e.timestampNs);

    auto dropped = [&] { ++stats_.eventsDroppedNotTarget; };
    switch (e.kind) {
    case EtwEventKind::ThreadStart:
        if (e.pid == cfg_.targetPid) {
            ++stats_.eventsAccepted;
            addThread(e.tid);
        } else if (tids_.count(e.tid) != 0) {
            ++stats_.eventsAccepted;      // the TID was reused by another process: forget it
            removeThread(e.tid, e.timestampNs);
        } else {
            dropped();
        }
        return;
    case EtwEventKind::ThreadEnd:
        if (e.pid == cfg_.targetPid || tids_.count(e.tid) != 0) {
            ++stats_.eventsAccepted;
            removeThread(e.tid, e.timestampNs);
        } else {
            dropped();
        }
        return;
    case EtwEventKind::ProcessEnd:
        if (e.pid == cfg_.targetPid) ++stats_.eventsAccepted; else dropped();
        return;
    case EtwEventKind::ContextSwitch:
        onContextSwitch(e);
        return;
    case EtwEventKind::ReadyThread: {
        if (tids_.count(e.tid) == 0) return dropped();
        ++stats_.eventsAccepted;
        readySince_.emplace(e.tid, e.timestampNs);   // already ready: keep the earlier time
        return;
    }
    case EtwEventKind::DiskIo:
    case EtwEventKind::FileIo:
        onIo(e);
        return;
    case EtwEventKind::HardFault: {
        if (tids_.count(e.tid) == 0) return dropped();
        ++stats_.eventsAccepted;
        // Cumulative totals never depend on a bin: an event delivered after its bin was finalized only loses its time-series row.
        ++processTotals_.hardFaults;
        processTotals_.hardFaultBytes += e.bytes;
        ++threadTotals_[e.tid].hardFaults;
        Bin* bin = nullptr;
        if (threadBin(e.timestampNs, e.tid, &bin)) {
            ++bin->hardFaults;
            bin->hardFaultBytes += e.bytes;
        }
        return;
    }
    case EtwEventKind::CpuSample: {
        if (tids_.count(e.tid) == 0) return dropped();
        ++stats_.eventsAccepted;
        ++processTotals_.samples;
        ++threadTotals_[e.tid].samples;
        Bin* bin = nullptr;
        if (ThreadBin* tb = threadBin(e.timestampNs, e.tid, &bin)) {
            ++tb->samples;
            ++bin->samples;
        }
        return;
    }
    // Library loads, memory requests, names and opened files belong to the detail collector.
    case EtwEventKind::ImageLoad:
    case EtwEventKind::ImageUnload:
    case EtwEventKind::VirtualAlloc:
    case EtwEventKind::ThreadName:
    case EtwEventKind::FileCreate: return;
    case EtwEventKind::WorkingSetOut: {
        if (e.pid != cfg_.targetPid) return dropped();
        ++stats_.eventsAccepted;
        processTotals_.wsOutPages += e.bytes;
        Bin* bin = nullptr;
        if (threadBin(e.timestampNs, 0, &bin)) {
            bin->wsOutPages += e.bytes;
            ++bin->wsOutEvents;
        }
        return;
    }
    }
}

void EtwAggregator::onContextSwitch(const EtwEvent& e) {
    const bool newIsTarget = tids_.count(e.tid) != 0;
    const bool oldIsTarget = tids_.count(e.tid2) != 0;
    auto running = running_.find(e.cpu);
    if (running == running_.end() && !newIsTarget && !oldIsTarget) {
        ++stats_.eventsDroppedNotTarget;
        return;
    }
    ++stats_.eventsAccepted;
    const std::int64_t ts = e.timestampNs;
    if (running != running_.end()) {
        if (running->second.tid == e.tid2) addSpan(Span::Cpu, e.tid2, running->second.since, ts);
        else ++stats_.cpuStateMismatches;
        running_.erase(running);
    }
    if (oldIsTarget) {
        if (e.state == kThreadStateWaiting) {
            ++processTotals_.waits;
            ++threadTotals_[e.tid2].waits;
            Bin* bin = nullptr;
            if (ThreadBin* tb = threadBin(ts, e.tid2, &bin)) {
                ++tb->waits;
                ++bin->waits;
            }
        } else if (e.state == kThreadStateReady || e.state == kThreadStateDeferredReady) {
            readySince_.emplace(e.tid2, ts);         // preempted: runnable again from now
        }
    }
    if (newIsTarget) {
        if (running_.size() >= cfg_.maxCpus) {
            ++stats_.cpuCapDrops;
        } else {
            running_[e.cpu] = RunState{e.tid, ts};
        }
        if (const auto r = readySince_.find(e.tid); r != readySince_.end()) {
            addSpan(Span::Ready, e.tid, r->second, ts);
            readySince_.erase(r);
        }
    }
}

void EtwAggregator::onIo(const EtwEvent& e) {
    const bool fromIoOrigin = e.origin == cfg_.ioOrigin;
    EtwIoTotals& cross = e.origin == EtwOrigin::Manifest ? stats_.ioFromManifest : stats_.ioFromKernel;
    bool target = false;
    if (e.kind == EtwEventKind::FileIo) {
        target = e.pid == cfg_.targetPid || (e.tid != 0 && tids_.count(e.tid) != 0);
        if (!target) {
            ++stats_.eventsDroppedNotTarget;
            return;
        }
        if (e.pid == cfg_.targetPid && e.tid != 0) addThread(e.tid);       // threads are also learned from their I/O
        fileObjects_.insert(e.fileObject);
        irps_.insert(e.irp);
        ++stats_.eventsAccepted;
        ++cross.fileOps;
        cross.fileBytes += e.bytes;
        if (!fromIoOrigin) return;
        ++processTotals_.fileOps;
        (e.write ? processTotals_.fileWriteBytes : processTotals_.fileReadBytes) += e.bytes;
        if (e.tid != 0 && tids_.count(e.tid) != 0) ++threadTotals_[e.tid].fileOps;
        Bin* bin = nullptr;
        if (threadBin(e.timestampNs, 0, &bin)) {
            ++bin->fileOps;
            (e.write ? bin->fileWriteBytes : bin->fileReadBytes) += e.bytes;
        }
        return;
    }
    // Disk completion: attributed by the issuing thread when the schema carries it, else by the file object or IRP of a
    // target file operation seen earlier (best effort, see docs\validation\B3-detailed.md).
    target = (e.tid != 0 && tids_.count(e.tid) != 0) || (e.fileObject != 0 && fileObjects_.contains(e.fileObject)) ||
             (e.irp != 0 && irps_.contains(e.irp));
    if (!target) {
        ++stats_.eventsDroppedNotTarget;
        return;
    }
    ++stats_.eventsAccepted;
    (e.write ? cross.diskWriteBytes : cross.diskReadBytes) += e.bytes;
    if (!fromIoOrigin) return;
    const std::int64_t latencyNs = static_cast<std::int64_t>(e.latencyTicks) * cfg_.responseTimeTickNs;
    Bin* bin = nullptr;
    const bool inBin = threadBin(e.timestampNs, 0, &bin) != nullptr;   // a late event still counts in the totals
    if (e.write) {
        processTotals_.diskWriteBytes += e.bytes;
        if (inBin) {
            bin->diskWriteBytes += e.bytes;
            ++bin->diskWriteOps;
        }
    } else {
        processTotals_.diskReadBytes += e.bytes;
        ++processTotals_.diskReadOps;
        processTotals_.diskReadLatencyNs += latencyNs;
        if (e.tid != 0 && tids_.count(e.tid) != 0) threadTotals_[e.tid].diskReadBytes += e.bytes;
        if (inBin) {
            bin->diskReadBytes += e.bytes;
            ++bin->diskReadOps;
            bin->diskReadLatencyNs += latencyNs;
        }
    }
}

void EtwAggregator::flushRunning(std::int64_t upTo) {
    for (auto& [cpu, state] : running_) {
        if (state.since < upTo) {
            addSpan(Span::Cpu, state.tid, state.since, upTo);
            state.since = upTo;
        }
    }
    for (auto& [tid, since] : readySince_) {
        if (since < upTo) {
            addSpan(Span::Ready, tid, since, upTo);
            since = upTo;
        }
    }
}

void EtwAggregator::finalizeBefore(std::int64_t binIndexExclusive) {
    while (!bins_.empty() && bins_.begin()->first < binIndexExclusive) {
        const auto it = bins_.begin();
        finalizeBin(it->first, it->second);
        bins_.erase(it);
    }
}

void EtwAggregator::emit(EtwRow row) {
    if (out_.size() >= cfg_.maxPendingRows) {
        ++stats_.rowsDropped;
        return;
    }
    ++stats_.rowsProduced;
    out_.push_back(std::move(row));
}

void EtwAggregator::finalizeBin(std::int64_t index, const Bin& bin) {
    const std::int64_t start = index * cfg_.binNs;
    const std::int64_t end = start + cfg_.binNs;
    auto proc = [&](const char* id, const char* unit, double value) {
        emit(EtwRow{start, end, EtwRowScope::Process, id, pidEntity(), unit, value});
    };
    if (bin.cpuNs > 0) proc(metric::kProcessCpuMs, "ms", static_cast<double>(bin.cpuNs) / kNsPerMs);
    if (bin.readyNs > 0) proc(metric::kProcessReadyMs, "ms", static_cast<double>(bin.readyNs) / kNsPerMs);
    if (bin.waits > 0) proc(metric::kProcessWaitCount, "count", bin.waits);
    if (bin.samples > 0) proc(metric::kProcessCpuSamples, "samples", bin.samples);
    if (bin.diskReadOps > 0) {
        proc(metric::kProcessDiskReadBytes, "bytes", static_cast<double>(bin.diskReadBytes));
        proc(metric::kProcessDiskReadLatencyMs, "ms", static_cast<double>(bin.diskReadLatencyNs) / bin.diskReadOps / kNsPerMs);
    }
    if (bin.diskWriteOps > 0) proc(metric::kProcessDiskWriteBytes, "bytes", static_cast<double>(bin.diskWriteBytes));
    if (bin.fileOps > 0) {
        proc(metric::kProcessFileIoOps, "count", bin.fileOps);
        if (bin.fileReadBytes > 0) proc(metric::kProcessFileReadBytes, "bytes", static_cast<double>(bin.fileReadBytes));
        if (bin.fileWriteBytes > 0) proc(metric::kProcessFileWriteBytes, "bytes", static_cast<double>(bin.fileWriteBytes));
    }
    if (bin.hardFaults > 0) {
        proc(metric::kProcessHardFaults, "count", bin.hardFaults);
        proc(metric::kProcessHardFaultBytes, "bytes", static_cast<double>(bin.hardFaultBytes));
    }
    if (bin.wsOutEvents > 0) proc(metric::kProcessWsOutPages, "pages", static_cast<double>(bin.wsOutPages));

    // Per-thread rows, capped to the threads with the highest running totals.
    std::vector<std::pair<std::uint32_t, const ThreadBin*>> active;
    for (const auto& [tid, tb] : bin.threads) {
        if (tid == 0) continue;
        if (tb.cpuNs > 0 || tb.readyNs > 0 || tb.waits > 0 || tb.samples > 0) active.emplace_back(tid, &tb);
    }
    auto rank = [&](const auto& a, const auto& b) {
        const auto& ta = threadTotals_.at(a.first);
        const auto& tb = threadTotals_.at(b.first);
        if (ta.cpuNs != tb.cpuNs) return ta.cpuNs > tb.cpuNs;
        if (ta.readyNs != tb.readyNs) return ta.readyNs > tb.readyNs;
        return a.first < b.first;
    };
    const std::size_t keep = std::min(active.size(), cfg_.maxThreadRows);
    std::partial_sort(active.begin(), active.begin() + static_cast<std::ptrdiff_t>(keep), active.end(), rank);
    for (std::size_t i = 0; i < keep; ++i) {
        const auto [tid, tb] = active[i];
        auto thr = [&](const char* id, const char* unit, double value) {
            emit(EtwRow{start, end, EtwRowScope::Thread, id, tidEntity(tid), unit, value});
        };
        if (tb->cpuNs > 0) thr(metric::kThreadCpuMs, "ms", static_cast<double>(tb->cpuNs) / kNsPerMs);
        if (tb->readyNs > 0) thr(metric::kThreadReadyMs, "ms", static_cast<double>(tb->readyNs) / kNsPerMs);
        if (tb->waits > 0) thr(metric::kThreadWaitCount, "count", tb->waits);
        if (tb->samples > 0) thr(metric::kThreadCpuSamples, "samples", tb->samples);
    }
}

std::vector<EtwRow> EtwAggregator::drain() {
    if (watermark_ != INT64_MIN && !finished_) {
        const std::int64_t safeIndex = floorDiv(watermark_ - cfg_.reorderSlackNs, cfg_.binNs);
        const std::int64_t safe = safeIndex * cfg_.binNs;
        if (safe > horizon_) {
            flushRunning(safe);
            finalizeBefore(safeIndex);
            horizon_ = safe;
        }
    }
    std::vector<EtwRow> rows;
    rows.swap(out_);
    return rows;
}

std::vector<EtwRow> EtwAggregator::finish(std::int64_t endNs) {
    if (!finished_) {
        for (auto& [cpu, state] : running_) addSpan(Span::Cpu, state.tid, state.since, std::max(endNs, state.since));
        running_.clear();
        for (auto& [tid, since] : readySince_) addSpan(Span::Ready, tid, since, std::max(endNs, since));
        readySince_.clear();
        finalizeBefore(INT64_MAX);
        finished_ = true;

        const std::int64_t start = cfg_.originNs;
        const std::int64_t end = std::max(endNs, start);
        const auto& f = cfg_.families;
        auto proc = [&](const std::string& suffix, const char* unit, double value) {
            emit(EtwRow{start, end, EtwRowScope::Process, metric::kProcessTotalPrefix + suffix, pidEntity(), unit, value});
        };
        const auto& p = processTotals_;
        if (f.scheduler) {
            proc("cpu_ms", "ms", static_cast<double>(p.cpuNs) / kNsPerMs);
            proc("ready_ms", "ms", static_cast<double>(p.readyNs) / kNsPerMs);
            proc("wait_count", "count", static_cast<double>(p.waits));
        }
        if (f.sampling) proc("cpu_samples", "samples", static_cast<double>(p.samples));
        if (f.disk) {
            proc("disk_read_bytes", "bytes", static_cast<double>(p.diskReadBytes));
            proc("disk_write_bytes", "bytes", static_cast<double>(p.diskWriteBytes));
            if (p.diskReadOps > 0)
                proc("disk_read_latency_ms", "ms", static_cast<double>(p.diskReadLatencyNs) / static_cast<double>(p.diskReadOps) / kNsPerMs);
        }
        if (f.file) {
            proc("file_io_ops", "count", static_cast<double>(p.fileOps));
            proc("file_read_bytes", "bytes", static_cast<double>(p.fileReadBytes));
            proc("file_write_bytes", "bytes", static_cast<double>(p.fileWriteBytes));
        }
        if (f.hardFaults) {
            proc("hard_faults", "count", static_cast<double>(p.hardFaults));
            proc("hard_fault_bytes", "bytes", static_cast<double>(p.hardFaultBytes));
        }
        if (f.wsSwap) proc("ws_swap_out_pages", "pages", static_cast<double>(p.wsOutPages));

        // Per-thread totals for the global top N threads.
        std::vector<std::uint32_t> order;
        order.reserve(threadTotals_.size());
        for (const auto& [tid, t] : threadTotals_) order.push_back(tid);
        std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
            const auto& ta = threadTotals_.at(a);
            const auto& tb = threadTotals_.at(b);
            if (ta.cpuNs != tb.cpuNs) return ta.cpuNs > tb.cpuNs;
            if (ta.readyNs != tb.readyNs) return ta.readyNs > tb.readyNs;
            if (ta.fileOps != tb.fileOps) return ta.fileOps > tb.fileOps;
            return a < b;
        });
        if (order.size() > cfg_.maxThreadRows) order.resize(cfg_.maxThreadRows);
        for (const auto tid : order) {
            const auto& t = threadTotals_.at(tid);
            auto thr = [&](const char* id, const char* unit, double value) {
                emit(EtwRow{start, end, EtwRowScope::Thread, id, tidEntity(tid), unit, value});
            };
            if (f.scheduler) {
                thr(metric::kThreadTotalCpuMs, "ms", static_cast<double>(t.cpuNs) / kNsPerMs);
                thr(metric::kThreadTotalReadyMs, "ms", static_cast<double>(t.readyNs) / kNsPerMs);
                thr(metric::kThreadTotalWaitCount, "count", static_cast<double>(t.waits));
            }
            if (f.file) thr(metric::kThreadTotalFileIoOps, "count", static_cast<double>(t.fileOps));
            // Manifest disk events do not name the issuing thread, so a per-thread disk total exists only for kernel events.
            if (f.disk && cfg_.ioOrigin == EtwOrigin::Kernel)
                thr(metric::kThreadTotalDiskReadBytes, "bytes", static_cast<double>(t.diskReadBytes));
            if (f.hardFaults) thr(metric::kThreadTotalHardFaults, "count", static_cast<double>(t.hardFaults));
            if (f.sampling) thr(metric::kThreadTotalCpuSamples, "samples", static_cast<double>(t.samples));
        }
    }
    std::vector<EtwRow> rows;
    rows.swap(out_);
    return rows;
}

}  // namespace ludoris::capture::etw
