#include "inventory/nvml/nvml_library.h"
#include "inventory/nvml/nvml_status.h"
#include "domain/metric_registry.h"
#include "fakes.h"

#include <gtest/gtest.h>

#include <set>
#include <string>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::nvml;

namespace {

// Behaviour of the injected NVML entry points is controlled through these globals (plain C function pointers).
struct Behavior {
    nvmlReturn_t util = NVML_SUCCESS;
    nvmlReturn_t memV2 = NVML_SUCCESS;
    nvmlReturn_t memV1 = NVML_SUCCESS;
    nvmlReturn_t tempV = NVML_SUCCESS;
    nvmlReturn_t temp = NVML_SUCCESS;
    nvmlReturn_t clock = NVML_SUCCESS;
    nvmlReturn_t power = NVML_SUCCESS;
    nvmlReturn_t events = NVML_SUCCESS;
    nvmlReturn_t throttle = NVML_SUCCESS;
    nvmlReturn_t pcie = NVML_SUCCESS;
    nvmlReturn_t throughput = NVML_SUCCESS;
    int init = NVML_SUCCESS;
    int shutdownCalls = 0;
    int initCalls = 0;
} g;

nvmlDevice_t fakeHandle() { return reinterpret_cast<nvmlDevice_t>(0x1234); }

nvmlReturn_t fInit() { ++g.initCalls; return g.init; }
nvmlReturn_t fShutdown() { ++g.shutdownCalls; return NVML_SUCCESS; }
nvmlReturn_t fCount(unsigned* c) { *c = 1; return NVML_SUCCESS; }
nvmlReturn_t fHandle(unsigned, nvmlDevice_t* d) { *d = fakeHandle(); return NVML_SUCCESS; }
nvmlReturn_t fUtil(nvmlDevice_t, nvmlUtilization_t* u) { if (g.util == NVML_SUCCESS) { u->gpu = 37; u->memory = 12; } return g.util; }
nvmlReturn_t fMemV2(nvmlDevice_t, nvmlMemory_v2_t* m) {
    if (g.memV2 == NVML_SUCCESS) { m->total = 1000; m->used = 400; m->free = 500; m->reserved = 100; }
    return g.memV2;
}
nvmlReturn_t fMemV1(nvmlDevice_t, nvmlMemory_t* m) {
    if (g.memV1 == NVML_SUCCESS) { m->total = 1100; m->used = 450; m->free = 650; }
    return g.memV1;
}
nvmlReturn_t fTempV(nvmlDevice_t, nvmlTemperature_t* t) {
    if (t->version != nvmlTemperature_v1) return NVML_ERROR_ARGUMENT_VERSION_MISMATCH;
    if (g.tempV == NVML_SUCCESS) t->temperature = 61;
    return g.tempV;
}
nvmlReturn_t fTemp(nvmlDevice_t, nvmlTemperatureSensors_t, unsigned* t) { if (g.temp == NVML_SUCCESS) *t = 55; return g.temp; }
nvmlReturn_t fClock(nvmlDevice_t, nvmlClockType_t type, unsigned* mhz) {
    if (g.clock == NVML_SUCCESS) *mhz = type == NVML_CLOCK_GRAPHICS ? 2400u : type == NVML_CLOCK_MEM ? 14000u : 2300u;
    return g.clock;
}
nvmlReturn_t fPower(nvmlDevice_t, unsigned* mw) { if (g.power == NVML_SUCCESS) *mw = 250000; return g.power; }
nvmlReturn_t fEvents(nvmlDevice_t, unsigned long long* r) { if (g.events == NVML_SUCCESS) *r = nvmlClocksEventReasonSwPowerCap; return g.events; }
nvmlReturn_t fThrottle(nvmlDevice_t, unsigned long long* r) { if (g.throttle == NVML_SUCCESS) *r = nvmlClocksEventReasonHwThermalSlowdown; return g.throttle; }
nvmlReturn_t fPcie(nvmlDevice_t, unsigned* v) { if (g.pcie == NVML_SUCCESS) *v = 4; return g.pcie; }
nvmlReturn_t fThroughput(nvmlDevice_t, nvmlPcieUtilCounter_t, unsigned* kb) { if (g.throughput == NVML_SUCCESS) *kb = 1234; return g.throughput; }

NvmlApi fullApi() {
    g = Behavior{};
    NvmlApi api;
    api.init = fInit;
    api.shutdown = fShutdown;
    api.getCount = fCount;
    api.getHandleByIndex = fHandle;
    api.getUtilizationRates = fUtil;
    api.getMemoryInfoV2 = fMemV2;
    api.getMemoryInfo = fMemV1;
    api.getTemperatureV = fTempV;
    api.getTemperature = fTemp;
    api.getClockInfo = fClock;
    api.getPowerUsage = fPower;
    api.getClocksEventReasons = fEvents;
    api.getClocksThrottleReasons = fThrottle;
    api.getCurrPcieGen = fPcie;
    api.getCurrPcieWidth = fPcie;
    api.getPcieThroughput = fThroughput;
    return api;
}

NvmlSample sampleWith(const NvmlApi& api) {
    auto outcome = NvmlLibrary::initializeWithApi(api, "fixture");
    EXPECT_TRUE(outcome.library != nullptr);
    auto devices = outcome.library->enumerateDevices();
    EXPECT_EQ(devices.size(), 1u);
    return devices.at(0).sample();
}

}  // namespace

TEST(NvmlStatusMapping, ReturnCodesMapToMetricStatuses) {
    EXPECT_EQ(statusFromNvml(NVML_SUCCESS), MetricStatus::Ok);
    EXPECT_EQ(statusFromNvml(NVML_ERROR_NOT_SUPPORTED), MetricStatus::Unsupported);
    EXPECT_EQ(statusFromNvml(NVML_ERROR_NO_PERMISSION), MetricStatus::Denied);
    EXPECT_EQ(statusFromNvml(NVML_ERROR_GPU_IS_LOST), MetricStatus::Lost);
    for (nvmlReturn_t other : {NVML_ERROR_UNINITIALIZED, NVML_ERROR_INVALID_ARGUMENT, NVML_ERROR_NOT_FOUND, NVML_ERROR_INSUFFICIENT_SIZE,
                               NVML_ERROR_DRIVER_NOT_LOADED, NVML_ERROR_TIMEOUT, NVML_ERROR_UNKNOWN, 12345})
        EXPECT_EQ(statusFromNvml(other), MetricStatus::Invalid) << other;
}

TEST(NvmlStatusMapping, NamesAndReasons) {
    EXPECT_EQ(nvmlReturnName(NVML_ERROR_NO_PERMISSION), "NVML_ERROR_NO_PERMISSION");
    EXPECT_EQ(nvmlReturnName(4242), "NVML_ERROR_4242");
    EXPECT_EQ(nvmlFailureReason("nvmlDeviceGetPowerUsage", NVML_ERROR_NOT_SUPPORTED), "nvmlDeviceGetPowerUsage: NVML_ERROR_NOT_SUPPORTED");
}

TEST(NvmlStatusMapping, ClockEventReasonDecoding) {
    EXPECT_EQ(describeClockEventReasons(0), "none");
    EXPECT_EQ(describeClockEventReasons(nvmlClocksEventReasonSwPowerCap | nvmlClocksEventReasonHwThermalSlowdown), "sw_power_cap, hw_thermal_slowdown");
    EXPECT_NE(describeClockEventReasons(1ULL << 40).find("unrecognized_bits"), std::string::npos);
}

TEST(NvmlSampling, EveryRegisteredGpuMetricHasAChannelAndViceVersa) {
    std::set<std::string> registry;
    for (const auto& m : allMetrics())
        if (m.id.rfind("gpu.", 0) == 0) registry.insert(std::string(m.id));
    std::set<std::string> sample;
    for (std::size_t i = 0; i < kGpuMetricCount; ++i) sample.insert(std::string(gpuMetricId(static_cast<GpuMetric>(i))));
    EXPECT_EQ(registry, sample);
    EXPECT_EQ(sample.size(), kGpuMetricCount) << "channel ids must be unique";
    for (const auto& id : sample) EXPECT_NE(findMetric(id), nullptr) << id;
}

TEST(NvmlSampling, AllSuccessReturnsOkValuesForEveryChannel) {
    const NvmlSample s = sampleWith(fullApi());
    for (std::size_t i = 0; i < kGpuMetricCount; ++i) {
        const auto& v = s.values[i];
        EXPECT_EQ(v.status, MetricStatus::Ok) << gpuMetricId(static_cast<GpuMetric>(i));
        EXPECT_TRUE(v.value.has_value());
    }
    EXPECT_EQ(*s.at(GpuMetric::UtilPercent).value, 37.0);
    EXPECT_EQ(*s.at(GpuMetric::MemUsedBytes).value, 400.0) << "v2 memory info is preferred";
    EXPECT_EQ(*s.at(GpuMetric::MemTotalBytes).value, 1000.0);
    EXPECT_EQ(*s.at(GpuMetric::TemperatureC).value, 61.0) << "nvmlDeviceGetTemperatureV is preferred";
    EXPECT_EQ(*s.at(GpuMetric::ClockEventReasons).value, static_cast<double>(nvmlClocksEventReasonSwPowerCap)) << "new clock-events name preferred";
    EXPECT_EQ(*s.at(GpuMetric::PowerMw).value, 250000.0);
    EXPECT_EQ(g.shutdownCalls, 1) << "the library object went out of scope inside sampleWith";
}

TEST(NvmlSampling, ErrorCodesBecomeStatusesNeverZeros) {
    NvmlApi api = fullApi();
    g.util = NVML_ERROR_NOT_SUPPORTED;
    g.tempV = NVML_ERROR_NO_PERMISSION;
    g.power = NVML_ERROR_GPU_IS_LOST;
    g.throughput = NVML_ERROR_UNKNOWN;
    const NvmlSample s = sampleWith(api);
    EXPECT_EQ(s.at(GpuMetric::UtilPercent).status, MetricStatus::Unsupported);
    EXPECT_EQ(s.at(GpuMetric::MemUtilPercent).status, MetricStatus::Unsupported);
    EXPECT_EQ(s.at(GpuMetric::TemperatureC).status, MetricStatus::Denied);
    EXPECT_EQ(s.at(GpuMetric::PowerMw).status, MetricStatus::Lost);
    EXPECT_EQ(s.at(GpuMetric::PcieTxKbPerS).status, MetricStatus::Invalid);
    EXPECT_EQ(s.at(GpuMetric::PcieRxKbPerS).status, MetricStatus::Invalid);
    for (GpuMetric m : {GpuMetric::UtilPercent, GpuMetric::TemperatureC, GpuMetric::PowerMw, GpuMetric::PcieTxKbPerS}) {
        EXPECT_FALSE(s.at(m).value.has_value()) << gpuMetricId(m) << ": a failed read must carry no value (not even 0)";
        EXPECT_FALSE(s.at(m).reason.empty());
    }
    EXPECT_EQ(s.at(GpuMetric::ClockGraphicsMhz).status, MetricStatus::Ok) << "unrelated channels are unaffected";
}

TEST(NvmlSampling, MemoryFallsBackToV1WhenV2IsDenied) {
    NvmlApi api = fullApi();
    g.memV2 = NVML_ERROR_NO_PERMISSION;
    const NvmlSample s = sampleWith(api);
    EXPECT_EQ(s.at(GpuMetric::MemUsedBytes).status, MetricStatus::Ok);
    EXPECT_EQ(*s.at(GpuMetric::MemUsedBytes).value, 450.0);
}

TEST(NvmlSampling, MemoryReportsTheErrorWhenBothVersionsFail) {
    NvmlApi api = fullApi();
    g.memV2 = NVML_ERROR_NO_PERMISSION;
    g.memV1 = NVML_ERROR_NOT_SUPPORTED;
    const NvmlSample s = sampleWith(api);
    EXPECT_FALSE(s.at(GpuMetric::MemUsedBytes).hasValue());
    EXPECT_EQ(s.at(GpuMetric::MemUsedBytes).status, MetricStatus::Denied) << "the preferred (v2) call's status is reported";
}

TEST(NvmlSampling, DeprecatedNamesAreUsedOnlyWhenTheNewOnesAreAbsent) {
    NvmlApi api = fullApi();
    api.getTemperatureV = nullptr;
    api.getClocksEventReasons = nullptr;
    const NvmlSample s = sampleWith(api);
    EXPECT_EQ(*s.at(GpuMetric::TemperatureC).value, 55.0);
    EXPECT_EQ(*s.at(GpuMetric::ClockEventReasons).value, static_cast<double>(nvmlClocksEventReasonHwThermalSlowdown));
}

TEST(NvmlSampling, NewNameFailureDoesNotSilentlyFallBackToTheDeprecatedOne) {
    NvmlApi api = fullApi();
    g.events = NVML_ERROR_NOT_SUPPORTED;
    const NvmlSample s = sampleWith(api);
    EXPECT_EQ(s.at(GpuMetric::ClockEventReasons).status, MetricStatus::Unsupported);
}

TEST(NvmlSampling, TemperatureStructVersionMismatchFallsBackToLegacyCall) {
    NvmlApi api = fullApi();
    g.tempV = NVML_ERROR_ARGUMENT_VERSION_MISMATCH;
    const NvmlSample s = sampleWith(api);
    EXPECT_EQ(*s.at(GpuMetric::TemperatureC).value, 55.0);
}

TEST(NvmlSampling, AbsentOptionalSymbolsAreUnsupportedWithAReason) {
    NvmlApi api = fullApi();
    api.getPowerUsage = nullptr;
    api.getPcieThroughput = nullptr;
    api.getTemperatureV = nullptr;
    api.getTemperature = nullptr;
    api.getClocksEventReasons = nullptr;
    api.getClocksThrottleReasons = nullptr;
    const NvmlSample s = sampleWith(api);
    for (GpuMetric m : {GpuMetric::PowerMw, GpuMetric::PcieTxKbPerS, GpuMetric::PcieRxKbPerS, GpuMetric::TemperatureC, GpuMetric::ClockEventReasons}) {
        EXPECT_EQ(s.at(m).status, MetricStatus::Unsupported) << gpuMetricId(m);
        EXPECT_NE(s.at(m).reason.find("not exported"), std::string::npos);
        EXPECT_FALSE(s.at(m).value.has_value());
    }
}

TEST(NvmlLibraryLifecycle, MissingMandatorySymbolMeansNotLoaded) {
    NvmlApi api = fullApi();
    api.getCount = nullptr;
    auto outcome = NvmlLibrary::initializeWithApi(api, "fixture");
    EXPECT_EQ(outcome.library, nullptr);
    EXPECT_EQ(outcome.info.status, MetricStatus::Unsupported);
    EXPECT_EQ(g.initCalls, 0);
}

TEST(NvmlLibraryLifecycle, InitFailureIsReportedWithItsMappedStatus) {
    NvmlApi api = fullApi();
    g.init = NVML_ERROR_DRIVER_NOT_LOADED;
    auto outcome = NvmlLibrary::initializeWithApi(api, "fixture");
    EXPECT_EQ(outcome.library, nullptr);
    EXPECT_EQ(outcome.info.status, MetricStatus::Invalid);
    EXPECT_NE(outcome.info.reason.find("NVML_ERROR_DRIVER_NOT_LOADED"), std::string::npos);
    EXPECT_EQ(g.shutdownCalls, 0) << "shutdown only after a successful init";
}

TEST(NvmlLibraryLifecycle, ShutdownIsPairedWithInitExactlyOnce) {
    NvmlApi api = fullApi();
    {
        auto outcome = NvmlLibrary::initializeWithApi(api, "fixture");
        ASSERT_TRUE(outcome.library);
        EXPECT_EQ(g.initCalls, 1);
        EXPECT_EQ(g.shutdownCalls, 0);
    }
    EXPECT_EQ(g.shutdownCalls, 1);
}

TEST(NvmlProviderBehavior, UnavailableRuntimeProducesAnErrorForSampleNotZeros) {
    NvmlApi api = fullApi();
    api.getCount = nullptr;
    NvmlProvider provider(NvmlLibrary::initializeWithApi(api, "fixture"));
    EXPECT_NE(provider.runtime().status, MetricStatus::Ok);
    auto s = provider.sample(0);
    ASSERT_FALSE(s);
    EXPECT_EQ(s.error().code, ErrorCode::Unavailable);
    EXPECT_FALSE(provider.probeProcessMemory(0).hasValue());
}

TEST(NvmlProviderBehavior, SamplesByIndexAndRejectsUnknownIndex) {
    NvmlApi api = fullApi();
    NvmlProvider provider(NvmlLibrary::initializeWithApi(api, "fixture"));
    EXPECT_EQ(provider.runtime().status, MetricStatus::Ok);
    auto s = provider.sample(0);
    ASSERT_TRUE(s);
    EXPECT_EQ(s.value().at(GpuMetric::UtilPercent).status, MetricStatus::Ok);
    auto bad = provider.sample(7);
    ASSERT_FALSE(bad);
    EXPECT_EQ(bad.error().code, ErrorCode::NotFound);
}

TEST(NvmlSampling, PcieThroughputCanBeSkippedAndIsThenNotCollected) {
    NvmlApi api = fullApi();
    auto outcome = NvmlLibrary::initializeWithApi(api, "fixture");
    ASSERT_TRUE(outcome.library);
    auto devices = outcome.library->enumerateDevices();
    ASSERT_EQ(devices.size(), 1u);
    NvmlSampleOptions options;
    options.pcieThroughput = false;
    const NvmlSample s = devices[0].sample(options);
    EXPECT_EQ(s.at(GpuMetric::PcieTxKbPerS).status, MetricStatus::NotCollected);
    EXPECT_EQ(s.at(GpuMetric::PcieRxKbPerS).status, MetricStatus::NotCollected);
    EXPECT_FALSE(s.at(GpuMetric::PcieTxKbPerS).value.has_value());
    EXPECT_EQ(s.at(GpuMetric::UtilPercent).status, MetricStatus::Ok);
    EXPECT_EQ(s.at(GpuMetric::PcieWidthCurrent).status, MetricStatus::Ok);
}
