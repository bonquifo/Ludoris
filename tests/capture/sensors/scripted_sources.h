#pragma once
// Test doubles for the sensor sampler: scripted OS readings and a collecting sink. Lives under tests\ only.
#include "capture/capture_events.h"
#include "capture/sensors/sensor_engine.h"
#include "capture/sensors/sensor_metrics.h"
#include "capture/sensors/sensor_sources.h"

#include <gtest/gtest.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace ludoris::capture::sensortest {

constexpr std::int64_t kSec = 1'000'000'000;

inline std::string luidText(std::uint64_t v) { return formatCanonicalLuid(v); }

// Every field is a plain value the test mutates between ticks; the *Calls counters show which sources were queried.
class ScriptedSources final : public ISensorSources {
public:
    SensorTargetInfo info;
    unsigned logical = 8;
    Measured<ProcessCpuTimes> procCpu = Measured<ProcessCpuTimes>::ok({});
    Measured<SystemCpuTimes> sysCpu = Measured<SystemCpuTimes>::ok({});
    Measured<ProcessMemoryCounters> procMem = Measured<ProcessMemoryCounters>::ok({});
    Measured<SystemMemoryCounters> sysMem = Measured<SystemMemoryCounters>::ok({1, 2, 3});
    Measured<ProcessIoTotals> procIo = Measured<ProcessIoTotals>::ok({});
    Measured<inventory::NvmlSample> gpu = Measured<inventory::NvmlSample>::missing(MetricStatus::Unsupported, "scripted: no NVML");
    PdhSnapshot pdh;

    int opens = 0, closes = 0;
    int procCpuCalls = 0, procIoCalls = 0, procMemCalls = 0, gpuCalls = 0, pdhCalls = 0;
    std::vector<bool> pcieRequests;
    std::vector<bool> reexpandRequests;
    // Runs at the start of every processCpu() call, i.e. once per tick, before the other readings of that tick.
    std::function<void(ScriptedSources&, int tick)> beforeTick;
    int tickCounter = 0;

    SensorTargetInfo open(const SensorTarget&) override {
        ++opens;
        return info;
    }
    void close() override { ++closes; }
    unsigned logicalProcessorCount() override { return logical; }
    Measured<ProcessCpuTimes> processCpu() override {
        ++procCpuCalls;
        if (beforeTick) beforeTick(*this, tickCounter);
        ++tickCounter;
        return procCpu;
    }
    Measured<SystemCpuTimes> systemCpu() override { return sysCpu; }
    Measured<ProcessMemoryCounters> processMemory() override {
        ++procMemCalls;
        return procMem;
    }
    Measured<SystemMemoryCounters> systemMemory() override { return sysMem; }
    Measured<ProcessIoTotals> processIo() override {
        ++procIoCalls;
        return procIo;
    }
    Measured<inventory::NvmlSample> gpuDevice(bool pcie) override {
        ++gpuCalls;
        pcieRequests.push_back(pcie);
        return gpu;
    }
    PdhSnapshot readPdh(bool reexpand) override {
        ++pdhCalls;
        reexpandRequests.push_back(reexpand);
        return pdh;
    }
};

class CollectingSink final : public ICaptureSink {
public:
    void onFrame(FrameSample&&) override {}
    void onSensor(SensorSample&& s) override {
        std::scoped_lock l(mu_);
        samples_.push_back(std::move(s));
    }
    void onEvent(CaptureEvent&& e) override {
        std::scoped_lock l(mu_);
        events_.push_back(std::move(e));
    }
    std::vector<SensorSample> samples() const {
        std::scoped_lock l(mu_);
        return samples_;
    }
    std::size_t size() const {
        std::scoped_lock l(mu_);
        return samples_.size();
    }
    std::vector<SensorSample> byMetric(const std::string& id) const {
        std::vector<SensorSample> out;
        for (auto& s : samples())
            if (s.metricId == id) out.push_back(s);
        return out;
    }

private:
    mutable std::mutex mu_;
    std::vector<SensorSample> samples_;
    std::vector<CaptureEvent> events_;
};

// The invariant of the whole feature: a value exists exactly when the status is ok.
inline void expectValueIffOk(const std::vector<SensorSample>& samples) {
    for (const auto& s : samples) {
        if (s.status == MetricStatus::Ok) {
            EXPECT_TRUE(s.value.has_value()) << s.metricId << " is ok without a value";
        } else {
            EXPECT_FALSE(s.value.has_value()) << s.metricId << " has a value with status " << nlohmann::json(s.status).dump();
            EXPECT_FALSE(s.reason.empty()) << s.metricId << " is not ok but has no reason";
        }
        EXPECT_LE(s.intervalStart.value, s.intervalEnd.value) << s.metricId;
        EXPECT_FALSE(s.source.empty()) << s.metricId;
        EXPECT_FALSE(s.unit.empty()) << s.metricId;
    }
}

inline AdapterIdentity nvidiaCard(const std::string& key, std::uint64_t luid) {
    AdapterIdentity a;
    a.adapterKey = key;
    a.luid = luidText(luid);
    a.name = "NVIDIA GeForce RTX 5090";
    a.vendorId = 0x10DE;
    a.isNvidia = true;
    return a;
}
inline AdapterIdentity amdIgpu(const std::string& key, std::uint64_t luid) {
    AdapterIdentity a;
    a.adapterKey = key;
    a.luid = luidText(luid);
    a.name = "AMD Radeon(TM) Graphics";
    a.vendorId = 0x1002;
    return a;
}

inline Measured<double> okD(double v) { return Measured<double>::ok(v); }

inline std::string engineInstance(unsigned pid, std::uint64_t luid, unsigned eng, const std::string& type) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "pid_%u_luid_0x%08X_0x%08X_phys_0_eng_%u_engtype_%s", pid, static_cast<unsigned>(luid >> 32),
                  static_cast<unsigned>(luid & 0xFFFFFFFFu), eng, type.c_str());
    return buf;
}

}  // namespace ludoris::capture::sensortest
