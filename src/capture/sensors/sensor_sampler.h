#pragma once
// B3.5 + B3.6: the 1 Hz sensor provider. One sampler thread paced by a high-resolution waitable timer (absolute deadlines,
// no drift, no busy loop) drives a SensorTickEngine over an ISensorSources bundle and delivers SensorSamples to the
// session sink. Adapter attribution (B3.6) runs inside the same ticks and reports through ProviderContext::onAttribution.
//
// Wiring (CaptureDeps::makeAuxProviders):
//   auto sources = makeSystemSensorSources(hardwareService);               // real OS sources; needs no elevation
//   providers.push_back(std::make_unique<SensorSampler>(sources));
// The HardwareService must outlive the sampler.
#include "../../platform/win_handle.h"
#include "../providers.h"
#include "adapter_attribution.h"
#include "sensor_engine.h"
#include "sensor_sources.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::inventory {
class HardwareService;
}

namespace ludoris::capture {

struct SensorSamplerOptions {
    int intervalMs = 0;                                 // 0: use ProviderContext::sampleIntervalMs (default 1000); clamped to 10..60000
    int pcieThroughputEveryS = 0;                       // 0: never read PCIe throughput (about 60 ms per read); otherwise at most this often
    int pdhFastExpandSeconds = 10;                      // re-expand the PDH wildcards every tick during this initial window
    int pdhReexpandSeconds = 10;                        // and this often afterwards
    AttributionOptions attribution;
    bool sampleThreads = true;                          // the game's thread names and processor use (Q2)
    std::string threadSkipReason;                       // non-empty: threads are not opened, and why is recorded
};

class SensorSampler final : public ICaptureProvider {
public:
    explicit SensorSampler(std::shared_ptr<ISensorSources> sources, SensorSamplerOptions options = {});
    ~SensorSampler() override;
    SensorSampler(const SensorSampler&) = delete;
    SensorSampler& operator=(const SensorSampler&) = delete;

    std::string name() const override { return "sensors"; }
    // Errors only when the clock/sink are missing or the timer/thread cannot be created. An unavailable source never fails
    // the start: it yields explicit non-ok samples every tick.
    Status start(const ProviderContext& ctx) override;
    // Joins the sampler thread, runs the final attribution evaluation, closes the sources and reports statistics.
    ProviderStopReport stop() override;
    nlohmann::json versions() const override;

private:
    struct Stats {
        std::map<std::string, std::int64_t> byStatus;
        std::int64_t samples = 0;
        std::int64_t ticks = 0;
        std::int64_t missedTicks = 0;
        std::vector<double> tickMs;
        double tickTotalMs = 0;   // wall time inside every tick, also past the cap on tickMs
    };
    void run();
    void deliver(SensorSample&& s);

    std::shared_ptr<ISensorSources> sources_;
    SensorSamplerOptions options_;

    std::mutex mu_;
    bool running_ = false;
    std::thread thread_;
    UniqueHandle stopEvent_;
    UniqueHandle timer_;
    std::atomic<bool> stopRequested_{false};

    // Copies of what the thread needs from the context.
    ProviderContext ctx_;
    std::int64_t intervalNs_ = 0;
    std::unique_ptr<SensorTickEngine> engine_;
    Stats stats_;
    std::int64_t lastTickNs_ = 0;
    double threadCpuSeconds_ = 0;
    double cpuAfterOpenSeconds_ = 0;
    double steadyWallSeconds_ = 0;
    double openMs_ = 0;
    std::uint64_t cyclesAfterOpen_ = 0;
    std::uint64_t cyclesTotal_ = 0;
    std::int64_t steadyStartQpc_ = 0;
    std::int64_t startQpc_ = 0;
};

// The real sources for this machine: Win32 (process/system CPU, memory, I/O), PDH (physical disk, GPU Engine, GPU Process
// Memory, GPU Adapter Memory) and NVML via the inventory. Constructing and querying them needs no elevation. The
// HardwareService is used for adapter resolution and NVML and must outlive the returned object.
std::shared_ptr<ISensorSources> makeSystemSensorSources(inventory::HardwareService& hardware);
// Same, with the adapter list and the NVML provider injected (tests, or callers that already hold them).
std::shared_ptr<ISensorSources> makeSystemSensorSources(std::shared_ptr<inventory::INvmlProvider> nvml,
                                                        std::function<Result<std::vector<GpuInfo>>()> listAdapters);

}  // namespace ludoris::capture
