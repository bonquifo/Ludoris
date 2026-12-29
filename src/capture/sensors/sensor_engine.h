#pragma once
// B3.5: the per-tick logic of the sensor sampler, free of threads and timers so it can be driven with scripted sources and
// explicit timestamps. SensorSampler (sensor_sampler.h) runs one of these on its sampler thread.
#include "../../domain/dto/capture.h"
#include "adapter_attribution.h"
#include "sensor_sources.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::capture {

struct SensorEngineConfig {
    SessionId session;
    std::uint32_t pid = 0;
    std::string adapterKey;                                   // the selected NVIDIA adapter
    std::int64_t pcieThroughputEveryNs = 0;                   // 0: never read PCIe throughput (it blocks ~60 ms per read)
    std::int64_t pdhFastExpandNs = 10 * kNanosPerSecond;      // re-expand wildcards every tick during this initial window
    std::int64_t pdhReexpandNs = 10 * kNanosPerSecond;        // and this often afterwards
    AttributionOptions attribution;
    bool sampleThreads = true;
    int storedThreads = 32;                                    // the busiest threads stored per tick
};

class SensorTickEngine {
public:
    using Emit = std::function<void(SensorSample&&)>;
    using OnAttribution = std::function<void(const std::string& status, const nlohmann::json& evidence)>;

    using OnFact = std::function<void(const std::string& kind, ElapsedNs at, nlohmann::json value)>;

    SensorTickEngine(ISensorSources& sources, SensorEngineConfig config, Emit emit, OnAttribution onAttribution);
    // Where the names and lifetimes of threads go. Optional.
    void setFactSink(OnFact onFact) { onFact_ = std::move(onFact); }
    // Writes each thread's summary; call once after the last tick.
    void finishThreads(ElapsedNs now);

    // After ISensorSources::open().
    void begin(const SensorTargetInfo& info);
    // One sampling tick at `now` (QPC-derived elapsed ns). The first tick only primes delta-based metrics (no sample for
    // them unless the reading is not ok); every later sample covers [previous tick, now].
    void tick(ElapsedNs now);
    // Final attribution evaluation at stop.
    AttributionUpdate finishAttribution(ElapsedNs now);

    int ticks() const { return ticks_; }
    int pdhExpansionsRequested() const { return pdhExpansions_; }
    // Wall time of every ISensorSources::readPdh call (collection plus any wildcard expansion), for the cost report.
    const std::vector<double>& pdhReadMs() const { return pdhReadMs_; }

private:
    struct Latch {
        bool latched = false;
        MetricStatus status = MetricStatus::NotCollected;
        std::string reason;
    };
    template <class T, class F>
    Measured<T> readLatched(Latch& latch, F&& read);

    void put(std::string metricId, MetricScope scope, const std::string& entity, const char* unit, const char* source,
             MetricStatus status, std::optional<double> value, std::string reason = {});
    void putMeasured(std::string metricId, MetricScope scope, const std::string& entity, const char* unit, const char* source,
                     const Measured<double>& m, double scale = 1.0, std::string okNote = {});

    void tickProcessCpu();
    void tickSystemCpu();
    void tickProcessMemory();
    void tickSystemMemory();
    void tickProcessIo();
    void tickGpuDevice(bool wantPcie);
    void tickPdh(bool reexpand);
    void tickDisk(const PdhSnapshot& snap);
    void tickGpuEngines(const PdhGroup& group);
    void tickGpuProcessMemory(const PdhGroup& group, std::string_view baseMetric, const char* what);
    void tickGpuAdapterMemory(const PdhGroup& group, std::string_view suffix, const char* what);
    void tickProcessCounters(const PdhSnapshot& snap);
    void tickThreads();
    void fact(const std::string& kind, nlohmann::json value);

    struct ThreadState {
        std::uint32_t number = 0;                  // order of first appearance in this recording
        std::uint32_t tid = 0;
        std::uint64_t cpu100ns = 0;
        std::string name;
        ElapsedNs firstSeen, lastSeen;
        double cpuSeconds = 0;
        double peakCores = 0;
    };

    ISensorSources& src_;
    SensorEngineConfig cfg_;
    Emit emit_;
    OnAttribution onAttribution_;
    SensorTargetInfo info_;
    std::unique_ptr<AdapterAttribution> attribution_;
    std::string pidText_;
    unsigned logical_ = 0;

    int ticks_ = 0;
    ElapsedNs tickStart_;
    ElapsedNs tickEnd_;
    std::int64_t dtNs_ = 0;
    std::optional<ElapsedNs> prevTick_;
    std::optional<ElapsedNs> firstTick_;
    std::optional<ElapsedNs> lastExpansion_;
    std::optional<ElapsedNs> lastPcie_;
    int pdhExpansions_ = 0;
    bool engineInstancesSeen_ = false;
    std::vector<double> pdhReadMs_;
    OnFact onFact_;
    Latch threadLatch_;
    std::map<std::pair<std::uint32_t, std::uint64_t>, ThreadState> threadStates_;   // (tid, creation time)
    std::uint32_t nextThreadNumber_ = 0;
    int threadsDenied_ = 0, threadsTotalPeak_ = 0;
    bool threadsTruncated_ = false, threadsSeen_ = false;

    Latch procCpuLatch_, sysCpuLatch_, procMemLatch_, sysMemLatch_, procIoLatch_;
    std::optional<ProcessCpuTimes> prevProcCpu_;
    std::optional<SystemCpuTimes> prevSysCpu_;
    std::optional<std::uint64_t> prevPageFaults_;
    std::optional<ProcessIoTotals> prevIo_;
};

}  // namespace ludoris::capture
