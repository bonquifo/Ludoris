#include "sensor_engine.h"

#include "sensor_metrics.h"

#include <windows.h>

#include <algorithm>
#include <map>

namespace ludoris::capture {

namespace sm = sensor_metrics;

namespace {

constexpr const char* kSrcProcessTimes = "win32.GetProcessTimes";
constexpr const char* kSrcSystemTimes = "win32.GetSystemTimes";
constexpr const char* kSrcProcessMemory = "win32.GetProcessMemoryInfo";
constexpr const char* kSrcSystemMemory = "win32.GlobalMemoryStatusEx+GetPerformanceInfo";
constexpr const char* kSrcProcessIo = "win32.GetProcessIoCounters";
constexpr const char* kSrcNvml = "nvml";
constexpr const char* kSrcPdhEngine = "pdh.gpu_engine";
constexpr const char* kSrcPdhProcessMemory = "pdh.gpu_process_memory";
constexpr const char* kSrcPdhAdapterMemory = "pdh.gpu_adapter_memory";
constexpr const char* kSrcPdhDisk = "pdh.physical_disk";
constexpr const char* kSrcPdhProcess = "pdh.process_v2";
constexpr const char* kSrcPdhCores = "pdh.processor_information";
constexpr const char* kSrcPdhEnergy = "pdh.energy_meter";
constexpr const char* kSrcThreads = "win32.GetThreadTimes";

struct NvmlChannel {
    inventory::GpuMetric metric;
    const char* suffix;
    const char* unit;
    double scale;
    bool pcie;                  // only read on the rare ticks that ask for PCIe throughput
};
constexpr NvmlChannel kNvmlChannels[] = {
    {inventory::GpuMetric::UtilPercent, "utilization_percent", "percent", 1.0, false},
    {inventory::GpuMetric::MemUsedBytes, "memory_used_bytes", "bytes", 1.0, false},
    {inventory::GpuMetric::TemperatureC, "temperature_c", "celsius", 1.0, false},
    {inventory::GpuMetric::ClockGraphicsMhz, "clock_graphics_mhz", "mhz", 1.0, false},
    {inventory::GpuMetric::ClockMemoryMhz, "clock_memory_mhz", "mhz", 1.0, false},
    {inventory::GpuMetric::ClockSmMhz, "clock_sm_mhz", "mhz", 1.0, false},
    {inventory::GpuMetric::PowerMw, "power_w", "watts", 0.001, false},
    {inventory::GpuMetric::ClockEventReasons, "clock_event_reasons", "bitmask", 1.0, false},
    {inventory::GpuMetric::PcieGenerationCurrent, "pcie_gen", "generation", 1.0, false},
    {inventory::GpuMetric::PcieWidthCurrent, "pcie_width", "lanes", 1.0, false},
    {inventory::GpuMetric::PcieTxKbPerS, "pcie_tx_kb_per_s", "kb_per_s", 1.0, true},
    {inventory::GpuMetric::PcieRxKbPerS, "pcie_rx_kb_per_s", "kb_per_s", 1.0, true},
};

}  // namespace

SensorTickEngine::SensorTickEngine(ISensorSources& sources, SensorEngineConfig config, Emit emit, OnAttribution onAttribution)
    : src_(sources), cfg_(std::move(config)), emit_(std::move(emit)), onAttribution_(std::move(onAttribution)) {
    pidText_ = std::to_string(cfg_.pid);
}

void SensorTickEngine::begin(const SensorTargetInfo& info) {
    info_ = info;
    logical_ = src_.logicalProcessorCount();
    attribution_ = std::make_unique<AdapterAttribution>(info_.adapters, cfg_.adapterKey, cfg_.attribution);
    if (cfg_.sampleThreads) src_.primeThreads();
}

void SensorTickEngine::put(std::string metricId, MetricScope scope, const std::string& entity, const char* unit, const char* source,
                           MetricStatus status, std::optional<double> value, std::string reason) {
    SensorSample s;
    s.session = cfg_.session;
    s.intervalStart = tickStart_;
    s.intervalEnd = tickEnd_;
    s.source = source;
    s.scope = scope;
    s.metricId = std::move(metricId);
    s.entityId = entity;
    s.unit = unit;
    s.reason = std::move(reason);
    if (status == MetricStatus::Ok && !value) {
        s.status = MetricStatus::Invalid;
        s.reason = "internal: a reading was reported ok without a value";
    } else if (status == MetricStatus::Ok) {
        s.status = MetricStatus::Ok;
        s.value = value;
    } else {
        s.status = status;   // never a value
    }
    if (s.status != MetricStatus::Ok && s.reason.empty())
        s.reason = "the source reported status " + nlohmann::json(s.status).get<std::string>() + " without giving a reason";
    emit_(std::move(s));
}

void SensorTickEngine::putMeasured(std::string metricId, MetricScope scope, const std::string& entity, const char* unit, const char* source,
                                   const Measured<double>& m, double scale, std::string okNote) {
    if (m.hasValue()) put(std::move(metricId), scope, entity, unit, source, MetricStatus::Ok, *m.value * scale, std::move(okNote));
    else put(std::move(metricId), scope, entity, unit, source, m.status == MetricStatus::Ok ? MetricStatus::Invalid : m.status, std::nullopt, m.reason);
}

template <class T, class F>
Measured<T> SensorTickEngine::readLatched(Latch& latch, F&& read) {
    if (latch.latched) return Measured<T>::missing(latch.status, latch.reason);
    Measured<T> r = read();
    // A denied or unsupported source will not change within a session: do not hammer it every second.
    if (r.status == MetricStatus::Denied || r.status == MetricStatus::Unsupported) {
        latch.latched = true;
        latch.status = r.status;
        latch.reason = r.reason;
    }
    return r;
}

void SensorTickEngine::tick(ElapsedNs now) {
    if (!firstTick_) firstTick_ = now;
    tickStart_ = prevTick_ ? *prevTick_ : now;
    tickEnd_ = now;
    dtNs_ = tickEnd_.value - tickStart_.value;

    tickProcessCpu();
    tickSystemCpu();
    tickProcessMemory();
    tickSystemMemory();
    tickProcessIo();

    bool wantPcie = false;
    if (cfg_.pcieThroughputEveryNs > 0 && (!lastPcie_ || now.value - lastPcie_->value >= cfg_.pcieThroughputEveryNs)) {
        wantPcie = true;
        lastPcie_ = now;
    }
    tickGpuDevice(wantPcie);

    // Instances come and go: while the process has not shown up in the GPU Engine counters yet (a fresh process takes a moment),
    // re-expand on every tick during the initial window; once it is listed, and after the window, at the slower period.
    const bool inFastWindow = !engineInstancesSeen_ && now.value - firstTick_->value < cfg_.pdhFastExpandNs;
    const std::int64_t period = inFastWindow ? 0 : cfg_.pdhReexpandNs;
    const bool reexpand = !lastExpansion_ || now.value - lastExpansion_->value >= period;
    if (reexpand) {
        lastExpansion_ = now;
        ++pdhExpansions_;
    }
    tickPdh(reexpand);
    tickThreads();

    prevTick_ = now;
    ++ticks_;
}

AttributionUpdate SensorTickEngine::finishAttribution(ElapsedNs now) {
    if (!attribution_) {
        AttributionUpdate u;
        u.status = AttributionStatus::Ambiguous;
        u.evidence = nlohmann::json{{"status", "ambiguous"}, {"reason", "the sampler never started"}, {"final", true}};
        return u;
    }
    return attribution_->finalize(now);
}

// ---- process and system CPU -----------------------------------------------------------------------------------------------

void SensorTickEngine::tickProcessCpu() {
    const auto r = readLatched<ProcessCpuTimes>(procCpuLatch_, [&] { return src_.processCpu(); });
    const auto missing = [&](MetricStatus st, const std::string& why) {
        put(std::string(sm::kCpuProcessCores), MetricScope::Process, pidText_, "core_equivalents", kSrcProcessTimes, st, std::nullopt, why);
        put(std::string(sm::kCpuProcessPercent), MetricScope::Process, pidText_, "percent", kSrcProcessTimes, st, std::nullopt, why);
    };
    if (!r.hasValue()) {
        prevProcCpu_.reset();
        missing(r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status, r.reason);
        return;
    }
    const ProcessCpuTimes cur = *r.value;
    if (!prevProcCpu_) {
        prevProcCpu_ = cur;   // priming
        return;
    }
    const ProcessCpuTimes prev = *prevProcCpu_;
    prevProcCpu_ = cur;
    if (cur.kernel100ns < prev.kernel100ns || cur.user100ns < prev.user100ns) {
        missing(MetricStatus::Invalid, "the process CPU time went backwards (counter reset or wraparound); re-priming");
        return;
    }
    if (dtNs_ <= 0) {
        missing(MetricStatus::Invalid, "the sampling interval was not positive");
        return;
    }
    const double busyNs = static_cast<double>((cur.kernel100ns - prev.kernel100ns) + (cur.user100ns - prev.user100ns)) * 100.0;
    const double cores = busyNs / static_cast<double>(dtNs_);
    put(std::string(sm::kCpuProcessCores), MetricScope::Process, pidText_, "core_equivalents", kSrcProcessTimes, MetricStatus::Ok, cores,
        "kernel + user CPU time of the process per second of wall time");
    if (logical_ == 0) {
        put(std::string(sm::kCpuProcessPercent), MetricScope::Process, pidText_, "percent", kSrcProcessTimes, MetricStatus::Unsupported, std::nullopt,
            "the logical processor count is unknown");
    } else {
        put(std::string(sm::kCpuProcessPercent), MetricScope::Process, pidText_, "percent", kSrcProcessTimes, MetricStatus::Ok,
            cores * 100.0 / static_cast<double>(logical_), "percent of all " + std::to_string(logical_) + " logical processors");
    }
}

void SensorTickEngine::tickSystemCpu() {
    const auto r = readLatched<SystemCpuTimes>(sysCpuLatch_, [&] { return src_.systemCpu(); });
    const std::string id(sm::kCpuSystemPercent);
    if (!r.hasValue()) {
        prevSysCpu_.reset();
        put(id, MetricScope::System, "system", "percent", kSrcSystemTimes, r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status, std::nullopt, r.reason);
        return;
    }
    const SystemCpuTimes cur = *r.value;
    if (!prevSysCpu_) {
        prevSysCpu_ = cur;
        return;
    }
    const SystemCpuTimes prev = *prevSysCpu_;
    prevSysCpu_ = cur;
    if (cur.idle100ns < prev.idle100ns || cur.kernel100ns < prev.kernel100ns || cur.user100ns < prev.user100ns) {
        put(id, MetricScope::System, "system", "percent", kSrcSystemTimes, MetricStatus::Invalid, std::nullopt, "the system CPU times went backwards; re-priming");
        return;
    }
    const double idle = static_cast<double>(cur.idle100ns - prev.idle100ns);
    const double total = static_cast<double>((cur.kernel100ns - prev.kernel100ns) + (cur.user100ns - prev.user100ns));
    if (total <= 0.0 || idle > total) {
        put(id, MetricScope::System, "system", "percent", kSrcSystemTimes, MetricStatus::Invalid, std::nullopt, "the system CPU times did not advance");
        return;
    }
    put(id, MetricScope::System, "system", "percent", kSrcSystemTimes, MetricStatus::Ok, 100.0 * (total - idle) / total, "busy share of all logical processors");
}

// ---- memory -------------------------------------------------------------------------------------------------------------------

void SensorTickEngine::tickProcessMemory() {
    const auto r = readLatched<ProcessMemoryCounters>(procMemLatch_, [&] { return src_.processMemory(); });
    const std::string ws(sm::kMemProcessWorkingSet), pv(sm::kMemProcessPrivate), pf(sm::kMemProcessPageFaults);
    if (!r.hasValue()) {
        prevPageFaults_.reset();
        const MetricStatus st = r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status;
        put(ws, MetricScope::Process, pidText_, "bytes", kSrcProcessMemory, st, std::nullopt, r.reason);
        put(pv, MetricScope::Process, pidText_, "bytes", kSrcProcessMemory, st, std::nullopt, r.reason);
        put(pf, MetricScope::Process, pidText_, "faults_per_s", kSrcProcessMemory, st, std::nullopt, r.reason);
        return;
    }
    const ProcessMemoryCounters cur = *r.value;
    put(ws, MetricScope::Process, pidText_, "bytes", kSrcProcessMemory, MetricStatus::Ok, static_cast<double>(cur.workingSetBytes), "resident pages including shared");
    put(pv, MetricScope::Process, pidText_, "bytes", kSrcProcessMemory, MetricStatus::Ok, static_cast<double>(cur.privateBytes), "private committed bytes");
    if (!prevPageFaults_) {
        prevPageFaults_ = cur.pageFaultCount;
        return;
    }
    const std::uint64_t prev = *prevPageFaults_;
    prevPageFaults_ = cur.pageFaultCount;
    if (cur.pageFaultCount < prev) {
        put(pf, MetricScope::Process, pidText_, "faults_per_s", kSrcProcessMemory, MetricStatus::Invalid, std::nullopt, "the page-fault counter went backwards; re-priming");
    } else if (dtNs_ <= 0) {
        put(pf, MetricScope::Process, pidText_, "faults_per_s", kSrcProcessMemory, MetricStatus::Invalid, std::nullopt, "the sampling interval was not positive");
    } else {
        put(pf, MetricScope::Process, pidText_, "faults_per_s", kSrcProcessMemory, MetricStatus::Ok,
            static_cast<double>(cur.pageFaultCount - prev) * 1e9 / static_cast<double>(dtNs_), "soft and hard page faults together");
    }
}

void SensorTickEngine::tickSystemMemory() {
    const auto r = readLatched<SystemMemoryCounters>(sysMemLatch_, [&] { return src_.systemMemory(); });
    const std::string a(sm::kMemSystemAvailable), c(sm::kMemSystemCommit), l(sm::kMemSystemCommitLimit);
    if (!r.hasValue()) {
        const MetricStatus st = r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status;
        for (const auto* id : {&a, &c, &l}) put(*id, MetricScope::System, "system", "bytes", kSrcSystemMemory, st, std::nullopt, r.reason);
        return;
    }
    put(a, MetricScope::System, "system", "bytes", kSrcSystemMemory, MetricStatus::Ok, static_cast<double>(r.value->availablePhysicalBytes));
    put(c, MetricScope::System, "system", "bytes", kSrcSystemMemory, MetricStatus::Ok, static_cast<double>(r.value->commitTotalBytes));
    put(l, MetricScope::System, "system", "bytes", kSrcSystemMemory, MetricStatus::Ok, static_cast<double>(r.value->commitLimitBytes));
}

// ---- process I/O --------------------------------------------------------------------------------------------------------------

void SensorTickEngine::tickProcessIo() {
    const auto r = readLatched<ProcessIoTotals>(procIoLatch_, [&] { return src_.processIo(); });
    const std::string rd(sm::kIoProcessRead), wr(sm::kIoProcessWrite);
    const std::string note(sm::kProcessIoNote);
    const auto missing = [&](MetricStatus st, const std::string& why) {
        put(rd, MetricScope::Process, pidText_, "bytes_per_s", kSrcProcessIo, st, std::nullopt, note + ": " + why);
        put(wr, MetricScope::Process, pidText_, "bytes_per_s", kSrcProcessIo, st, std::nullopt, note + ": " + why);
    };
    if (!r.hasValue()) {
        prevIo_.reset();
        missing(r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status, r.reason);
        return;
    }
    const ProcessIoTotals cur = *r.value;
    if (!prevIo_) {
        prevIo_ = cur;
        return;
    }
    const ProcessIoTotals prev = *prevIo_;
    prevIo_ = cur;
    if (cur.readBytes < prev.readBytes || cur.writeBytes < prev.writeBytes) {
        missing(MetricStatus::Invalid, "the I/O counters went backwards (counter reset); re-priming");
        return;
    }
    if (dtNs_ <= 0) {
        missing(MetricStatus::Invalid, "the sampling interval was not positive");
        return;
    }
    const double perS = 1e9 / static_cast<double>(dtNs_);
    put(rd, MetricScope::Process, pidText_, "bytes_per_s", kSrcProcessIo, MetricStatus::Ok, static_cast<double>(cur.readBytes - prev.readBytes) * perS, note);
    put(wr, MetricScope::Process, pidText_, "bytes_per_s", kSrcProcessIo, MetricStatus::Ok, static_cast<double>(cur.writeBytes - prev.writeBytes) * perS, note);
}

// ---- GPU device (NVML) --------------------------------------------------------------------------------------------------------

void SensorTickEngine::tickGpuDevice(bool wantPcie) {
    const std::string key = cfg_.adapterKey;
    if (!info_.selected.hasValue()) {
        put(sm::gpuDeviceId(key, "device"), MetricScope::Device, key, "state", kSrcNvml,
            info_.selected.status == MetricStatus::Ok ? MetricStatus::Invalid : info_.selected.status, std::nullopt, info_.selected.reason);
        return;
    }
    const auto r = src_.gpuDevice(wantPcie);
    if (!r.hasValue()) {
        put(sm::gpuDeviceId(key, "device"), MetricScope::Device, key, "state", kSrcNvml, r.status == MetricStatus::Ok ? MetricStatus::Invalid : r.status,
            std::nullopt, r.reason);
        return;
    }
    for (const auto& ch : kNvmlChannels) {
        if (ch.pcie && !wantPcie) continue;
        putMeasured(sm::gpuDeviceId(key, ch.suffix), MetricScope::Device, key, ch.unit, kSrcNvml, r.value->at(ch.metric), ch.scale,
                    "board level, selected GPU only");
    }
}

// ---- process counters, cores and threads --------------------------------------------------------------------------------------

void SensorTickEngine::tickProcessCounters(const PdhSnapshot& snap) {
    if (snap.process) {
        putMeasured(std::string(sm::kProcessVirtualBytes), MetricScope::Process, pidText_, "bytes", kSrcPdhProcess,
                    snap.process->virtualBytes, 1.0, "address space reserved or in use, as Windows counts it");
        putMeasured(std::string(sm::kProcessThreads), MetricScope::Process, pidText_, "count", kSrcPdhProcess, snap.process->threadCount);
        putMeasured(std::string(sm::kProcessHandles), MetricScope::Process, pidText_, "count", kSrcPdhProcess, snap.process->handleCount);
    }
    if (snap.cpuPackagePowerWatts)
        putMeasured(std::string(sm::kCpuPackagePower), MetricScope::System, "", "watts", kSrcPdhEnergy, *snap.cpuPackagePowerWatts);
    for (const auto& core : snap.cores) {
        putMeasured(std::string(sm::kCoreBusy), MetricScope::System, core.instance, "percent", kSrcPdhCores, core.busyPercent);
        putMeasured(std::string(sm::kCorePerformance), MetricScope::System, core.instance, "percent", kSrcPdhCores, core.performancePercent);
    }
}

void SensorTickEngine::fact(const std::string& kind, nlohmann::json value) {
    if (onFact_) onFact_(kind, tickEnd_, std::move(value));
}

void SensorTickEngine::tickThreads() {
    if (!cfg_.sampleThreads || threadLatch_.latched) return;
    const auto reading = src_.threads();
    if (!reading) return;
    if (!reading->hasValue()) {
        const MetricStatus st = reading->status == MetricStatus::Ok ? MetricStatus::Invalid : reading->status;
        put(std::string(sm::kBusiestThreadCores), MetricScope::Process, pidText_, "core_equivalents", kSrcThreads, st, std::nullopt, reading->reason);
        if (st == MetricStatus::Denied || st == MetricStatus::Unsupported) {
            threadLatch_.latched = true;
            fact("thread_sampling", {{"status", "unavailable"}, {"reason", reading->reason}});
        }
        return;
    }
    const ThreadsReading& r = *reading->value;
    threadsSeen_ = true;
    threadsDenied_ = std::max(threadsDenied_, r.denied);
    threadsTotalPeak_ = std::max(threadsTotalPeak_, r.total);
    threadsTruncated_ = threadsTruncated_ || r.truncated;
    if (r.listed)
        put(std::string(sm::kProcessThreads) + ".listed", MetricScope::Process, pidText_, "count", kSrcThreads, MetricStatus::Ok,
            static_cast<double>(r.total));

    std::vector<std::pair<double, std::uint32_t>> shares;   // (cores, thread number)
    // Threads not seen before are numbered oldest first, so that number 1 is the thread the program started with.
    std::vector<const ThreadReading*> ordered;
    ordered.reserve(r.threads.size());
    for (const ThreadReading& t : r.threads) ordered.push_back(&t);
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const ThreadReading* a, const ThreadReading* b) { return a->creation100ns < b->creation100ns; });
    for (const ThreadReading* each : ordered) {
        const ThreadReading& t = *each;
        const auto key = std::make_pair(t.tid, t.creation100ns);
        auto it = threadStates_.find(key);
        if (it == threadStates_.end()) {
            ThreadState state;
            state.number = nextThreadNumber_++;
            state.tid = t.tid;
            state.cpu100ns = t.cpu100ns;
            state.name = t.name;
            state.firstSeen = state.lastSeen = tickEnd_;
            fact("thread", {{"n", state.number}, {"tid", t.tid}, {"name", t.name}, {"first_s", static_cast<double>(tickEnd_.value) / 1e9}});
            threadStates_.emplace(key, std::move(state));
            continue;   // the first reading only primes the CPU time
        }
        ThreadState& state = it->second;
        if (!t.name.empty() && t.name != state.name) {
            state.name = t.name;
            fact("thread_name", {{"n", state.number}, {"name", t.name}});
        }
        const std::uint64_t prev = state.cpu100ns;
        state.cpu100ns = t.cpu100ns;
        state.lastSeen = tickEnd_;
        if (dtNs_ <= 0 || t.cpu100ns < prev) continue;
        const double busyNs = static_cast<double>(t.cpu100ns - prev) * 100.0;
        const double cores = busyNs / static_cast<double>(dtNs_);
        state.cpuSeconds += busyNs / 1e9;
        state.peakCores = std::max(state.peakCores, cores);
        shares.emplace_back(cores, state.number);
    }
    if (shares.empty()) return;
    std::sort(shares.begin(), shares.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    put(std::string(sm::kBusiestThreadCores), MetricScope::Process, pidText_, "core_equivalents", kSrcThreads, MetricStatus::Ok, shares.front().first,
        "the single busiest thread of the game in this second");
    const std::size_t keep = std::min(shares.size(), static_cast<std::size_t>(std::max(0, cfg_.storedThreads)));
    for (std::size_t i = 0; i < keep; ++i)
        put(std::string(sm::kThreadCores), MetricScope::Thread, std::to_string(shares[i].second), "core_equivalents", kSrcThreads,
            MetricStatus::Ok, shares[i].first);
}

void SensorTickEngine::finishThreads(ElapsedNs now) {
    if (!threadsSeen_) return;
    tickEnd_ = now;
    for (const auto& [key, state] : threadStates_)
        fact("thread_end", {{"n", state.number}, {"last_s", static_cast<double>(state.lastSeen.value) / 1e9},
                            {"cpu_s", state.cpuSeconds}, {"peak_cores", state.peakCores}});
    fact("thread_sampling", {{"status", "ok"}, {"threads_peak", threadsTotalPeak_}, {"denied", threadsDenied_}, {"truncated", threadsTruncated_}});
}

// ---- PDH: disk, GPU engines, GPU memory ---------------------------------------------------------------------------------------

void SensorTickEngine::tickPdh(bool reexpand) {
    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceCounter(&t0);
    const PdhSnapshot snap = src_.readPdh(reexpand);
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&freq);
    if (pdhReadMs_.size() < 200'000) pdhReadMs_.push_back(static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
    tickProcessCounters(snap);
    tickDisk(snap);
    tickGpuEngines(snap.gpuEngine);
    tickGpuProcessMemory(snap.gpuProcessDedicated, sm::kGpuProcessMemDedicated, "dedicated");
    tickGpuProcessMemory(snap.gpuProcessShared, sm::kGpuProcessMemShared, "shared");
    tickGpuAdapterMemory(snap.gpuAdapterDedicated, "memory_dedicated_bytes", "dedicated");
    tickGpuAdapterMemory(snap.gpuAdapterShared, "memory_shared_bytes", "shared");
}

void SensorTickEngine::tickDisk(const PdhSnapshot& snap) {
    if (!info_.diskNumber.hasValue()) {
        put(std::string(sm::kDiskMapping), MetricScope::Device, info_.volume.empty() ? std::string("unknown") : info_.volume, "state", kSrcPdhDisk,
            info_.diskNumber.status == MetricStatus::Ok ? MetricStatus::Invalid : info_.diskNumber.status, std::nullopt, info_.diskNumber.reason);
        return;
    }
    const int n = *info_.diskNumber.value;
    const std::string entity = info_.volume.empty() ? "disk:" + std::to_string(n) : info_.volume;
    const std::string note = "physical disk " + std::to_string(n) + " (cache and other volumes on the disk included)";
    putMeasured(sm::diskId(n, "read_bytes_per_s"), MetricScope::Device, entity, "bytes_per_s", kSrcPdhDisk, snap.disk.readBytesPerSecond, 1.0, note);
    putMeasured(sm::diskId(n, "queue_length"), MetricScope::Device, entity, "count", kSrcPdhDisk, snap.disk.queueLength, 1.0, note);

    // "Avg. Disk sec/Read" reads 0 when no read completed in the interval; that is "no data", not a zero latency.
    const std::string latencyId = sm::diskId(n, "avg_read_latency_ms");
    if (snap.disk.avgReadSeconds.hasValue() && snap.disk.readsPerSecond.hasValue() && *snap.disk.readsPerSecond.value <= 0.0) {
        put(latencyId, MetricScope::Device, entity, "ms", kSrcPdhDisk, MetricStatus::NotCollected, std::nullopt, "no read request completed in the interval, so there is no latency");
    } else if (snap.disk.avgReadSeconds.hasValue() && !snap.disk.readsPerSecond.hasValue()) {
        put(latencyId, MetricScope::Device, entity, "ms", kSrcPdhDisk, MetricStatus::NotCollected, std::nullopt,
            "the read rate is unavailable, so a latency cannot be told from an idle disk: " + snap.disk.readsPerSecond.reason);
    } else {
        putMeasured(latencyId, MetricScope::Device, entity, "ms", kSrcPdhDisk, snap.disk.avgReadSeconds, 1000.0, note);
    }
}

namespace {
constexpr double kMaxEnginePercent = 1000.0;
}

void SensorTickEngine::tickGpuEngines(const PdhGroup& g) {
    const std::string idState(sm::kGpuProcessEngine);
    if (g.status != MetricStatus::Ok) {
        put(idState, MetricScope::Process, pidText_, "percent", kSrcPdhEngine, g.status, std::nullopt, g.reason);
        return;   // no observation: the attribution stays undecided rather than guessing
    }
    struct Group {
        double sum = 0;
        bool allOk = true;
        MetricStatus badStatus = MetricStatus::NotCollected;
        std::string badReason;
        int instances = 0;
    };
    std::map<std::pair<std::string, std::string>, Group> groups;   // (luid, normalized engine type)
    for (const auto& item : g.items) {
        const auto parsed = parseGpuEngineInstance(item.instance);
        if (!parsed || parsed->pid != cfg_.pid) continue;
        Group& grp = groups[{parsed->luid, normalizeEngineType(parsed->engineType)}];
        ++grp.instances;
        // A counter that went backwards comes out as an enormous number. Drivers do report somewhat above 100 % per engine,
        // so only values no engine could reach are refused.
        const bool impossible = item.value.hasValue() && !(*item.value.value >= 0 && *item.value.value <= kMaxEnginePercent);
        if (item.value.hasValue() && !impossible) {
            grp.sum += *item.value.value;
        } else if (impossible && grp.allOk) {
            grp.allOk = false;
            grp.badStatus = MetricStatus::Invalid;
            grp.badReason = "Windows reported an impossible utilization for this engine, so there is no value for this interval";
        } else if (grp.allOk) {
            grp.allOk = false;
            grp.badStatus = item.value.status == MetricStatus::Ok ? MetricStatus::Invalid : item.value.status;
            grp.badReason = item.value.reason;
        }
    }
    if (!groups.empty()) engineInstancesSeen_ = true;
    if (groups.empty()) {
        put(idState, MetricScope::Process, pidText_, "percent", kSrcPdhEngine, MetricStatus::NotCollected, std::nullopt,
            "no GPU engine instance exists for pid " + pidText_ + " yet (the process has not used the GPU, or Windows has not listed it)");
    }
    std::vector<EngineActivity> activity;
    for (const auto& [key, grp] : groups) {
        const std::string id = sm::gpuEngineId(key.first, key.second);
        if (!grp.allOk) {
            put(id, MetricScope::Process, pidText_, "percent", kSrcPdhEngine, grp.badStatus, std::nullopt, grp.badReason);
            continue;
        }
        put(id, MetricScope::Process, pidText_, "percent", kSrcPdhEngine, MetricStatus::Ok, grp.sum,
            "OS-reported GPU engine utilization summed over " + std::to_string(grp.instances) + " engine instance(s) of this type");
        activity.push_back(EngineActivity{key.first, key.second, grp.sum});
    }
    if (attribution_) {
        if (const auto update = attribution_->observe(tickEnd_, activity); update && onAttribution_)
            onAttribution_(std::string(toString(update->status)), update->evidence);
    }
}

void SensorTickEngine::tickGpuProcessMemory(const PdhGroup& g, std::string_view baseMetric, const char* what) {
    const std::string base(baseMetric);
    if (g.status != MetricStatus::Ok) {
        put(base, MetricScope::Process, pidText_, "bytes", kSrcPdhProcessMemory, g.status, std::nullopt, g.reason);
        return;
    }
    bool any = false;
    for (const auto& item : g.items) {
        const auto parsed = parseGpuProcessMemoryInstance(item.instance);
        if (!parsed || parsed->pid != cfg_.pid) continue;
        any = true;
        putMeasured(sm::gpuProcessMemId(baseMetric, parsed->luid), MetricScope::Process, pidText_, "bytes", kSrcPdhProcessMemory, item.value, 1.0,
                    std::string(sm::kOsReportedVramNote) + " (" + what + ")");
    }
    if (!any)
        put(base, MetricScope::Process, pidText_, "bytes", kSrcPdhProcessMemory, MetricStatus::NotCollected, std::nullopt,
            "no GPU Process Memory instance exists for pid " + pidText_ + " yet");
}

void SensorTickEngine::tickGpuAdapterMemory(const PdhGroup& g, std::string_view suffix, const char* what) {
    if (!info_.selected.hasValue()) return;   // the device sample already explains why the adapter is unknown
    const std::string luid = info_.selected.value->luid;
    const std::string id = sm::gpuAdapterMemId(luid, suffix);
    if (g.status != MetricStatus::Ok) {
        put(id, MetricScope::Device, luid, "bytes", kSrcPdhAdapterMemory, g.status, std::nullopt, g.reason);
        return;
    }
    for (const auto& item : g.items) {
        const auto parsed = parseGpuAdapterMemoryInstance(item.instance);
        if (!parsed || *parsed != luid) continue;
        putMeasured(id, MetricScope::Device, luid, "bytes", kSrcPdhAdapterMemory, item.value, 1.0, std::string(sm::kDeviceAggregateNote) + " (" + what + ")");
        return;
    }
    put(id, MetricScope::Device, luid, "bytes", kSrcPdhAdapterMemory, MetricStatus::NotCollected, std::nullopt, "Windows lists no GPU Adapter Memory instance for the selected adapter");
}

}  // namespace ludoris::capture
