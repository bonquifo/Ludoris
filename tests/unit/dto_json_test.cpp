#include "domain/dto/analysis.h"
#include "domain/dto/capture.h"
#include "domain/dto/game.h"
#include "domain/dto/hardware.h"
#include "platform/uuid_gen.h"

#include <gtest/gtest.h>

using namespace ludoris;

namespace {
template <class T>
void expectRoundTrip(const T& original) {
    const nlohmann::json j = original;
    const T back = j.get<T>();
    EXPECT_EQ(nlohmann::json(back), j);
}
}  // namespace

TEST(DtoJson, GameProfileAndBuild) {
    GameProfile g;
    g.id = newId<GameTag>();
    g.displayName = "Spiel mit Ümläuten \xE2\x9C\x93";
    g.selectedPath = "D:\\Games\\Own Test\\game.exe";
    g.rememberPath = true;
    g.createdUtc = UtcMicros{1'766'000'000'000'000LL};
    g.updatedUtc = UtcMicros{1'766'000'000'000'001LL};
    expectRoundTrip(g);

    GameProfile noPath;
    noPath.id = newId<GameTag>();
    noPath.availability = Availability::PathNotSaved;
    const nlohmann::json j = noPath;
    EXPECT_TRUE(j["selectedPath"].is_null()) << "an unsaved path is null, never an empty string";

    GameBuild b;
    b.id = newId<BuildTag>();
    b.gameId = g.id;
    b.sha256 = std::string(64, 'a');
    b.fileSize = ByteCount{5'000'000'000LL};  // > 4 GiB
    b.modifiedUtc = UtcMicros{1};
    b.fileVersion = "1.2.3.4";
    expectRoundTrip(b);
    EXPECT_EQ(nlohmann::json(b).get<GameBuild>().fileSize.value, 5'000'000'000LL);
}

TEST(DtoJson, HardwareSnapshotKeepsMissingValuesMissing) {
    HardwareSnapshot s;
    s.id = newId<SnapshotTag>();
    s.collectedUtc = UtcMicros{1'766'000'000'000'000LL};
    s.osBuild = "10.0.26300.1";
    s.cpu.brand = "Test CPU";
    s.cpu.logicalProcessors = 32;
    s.cpu.microarchitecture = Measured<std::string>::missing(MetricStatus::Unsupported, "not in table");
    s.cpu.l3Bytes = Measured<std::int64_t>::ok(67'108'864);
    s.memory.totalPhysical = ByteCount{134'881'894'400LL};
    s.memory.channelMode = Measured<std::string>::missing(MetricStatus::NotCollected, "not verifiable");
    GpuInfo gpu;
    gpu.adapterKey = "pci:0000:01:00.0";
    gpu.isNvidia = true;
    gpu.dedicatedVramBytes = Measured<std::int64_t>::ok(34'190'958'592LL);
    gpu.mappingQuality = AdapterMappingQuality::ExactPci;
    gpu.pcieCurrent = Measured<std::string>::missing(MetricStatus::Denied, "driver refused");
    s.gpus.push_back(gpu);
    s.capabilityStatuses["nvml.loaded"] = MetricStatus::Ok;
    s.capabilityStatuses["etw.realtime_rights"] = MetricStatus::Denied;
    expectRoundTrip(s);

    const auto back = nlohmann::json(s).get<HardwareSnapshot>();
    EXPECT_FALSE(back.cpu.microarchitecture.hasValue());
    EXPECT_EQ(back.cpu.microarchitecture.status, MetricStatus::Unsupported);
    EXPECT_EQ(back.gpus.at(0).pcieCurrent.status, MetricStatus::Denied);
    EXPECT_EQ(back.gpus.at(0).mappingQuality, AdapterMappingQuality::ExactPci);
    EXPECT_EQ(back.capabilityStatuses.at("etw.realtime_rights"), MetricStatus::Denied);
}

TEST(DtoJson, CaptureRequestAndStatus) {
    CaptureRequest r;
    r.gameId = newId<GameTag>();
    r.buildId = newId<BuildTag>();
    r.adapterId = "pci:0000:01:00.0";
    r.maxSpoolBytes = 256LL * 1024 * 1024;
    r.attachPid = 4'000'000'000u;  // > INT32_MAX
    expectRoundTrip(r);
    EXPECT_EQ(nlohmann::json(r).get<CaptureRequest>().attachPid.value(), 4'000'000'000u);

    CaptureStatus st;
    st.sessionId = newId<SessionTag>();
    st.state = CaptureState::Recording;
    st.process = ProcessIdentity{1234, 133'800'000'000'000'000LL, "00000000:0000000000000042"};
    st.elapsed = ElapsedNs{12'345'678'901LL};
    st.capabilityStatuses["frames.presentmon"] = MetricStatus::Ok;
    expectRoundTrip(st);
}

TEST(DtoJson, FrameSampleKeepsAbsentTimingsAbsent) {
    FrameSample f;
    f.session = newId<SessionTag>();
    f.process = ProcessIdentity{4321, 1, "x"};
    f.swapchainKey = "0x000001A2B3C4D5E6";
    f.providerSequence = 18'446'744'073'709'551'000ULL;  // near uint64 max
    f.qpcTicks = 987'654'321'012'345LL;
    f.elapsed = ElapsedNs{5'000'000'000LL};
    f.duration = Milliseconds{6.944};
    f.cpuBusyMs = 2.5;  // gpuBusyMs deliberately absent
    const nlohmann::json j = f;
    EXPECT_TRUE(j["gpuBusyMs"].is_null());
    const auto back = j.get<FrameSample>();
    EXPECT_FALSE(back.gpuBusyMs.has_value());
    EXPECT_EQ(*back.cpuBusyMs, 2.5);
    EXPECT_EQ(back.providerSequence, f.providerSequence);
    EXPECT_EQ(back.qpcTicks, f.qpcTicks);
}

TEST(DtoJson, SensorSampleWithMissingValue) {
    SensorSample s;
    s.session = newId<SessionTag>();
    s.intervalStart = ElapsedNs{0};
    s.intervalEnd = ElapsedNs{1'000'000'000};
    s.source = "nvml";
    s.scope = MetricScope::Device;
    s.metricId = "gpu.temperature_c";
    s.status = MetricStatus::Unsupported;
    s.reason = "not reported";
    expectRoundTrip(s);
    EXPECT_TRUE(nlohmann::json(s)["value"].is_null());
}

TEST(DtoJson, AnalysisObjects) {
    Evidence e;
    e.id = newId<EvidenceTag>();
    e.build = newId<BuildTag>();
    e.source = "pe_parser";
    e.location = {"rva", {{"module", "d3d12.dll"}, {"rva", 4096}}};
    e.observed = "d3d12.dll";
    expectRoundTrip(e);

    Finding f;
    f.id = newId<FindingTag>();
    f.session = newId<SessionTag>();
    f.ruleId = "D01";
    f.ruleVersion = "1.0.0";
    f.classification = "gpu_limited";
    f.confidence = Confidence::Possible;
    f.evidenceIds = {e.id};
    f.window = TimeWindow{ElapsedNs{0}, ElapsedNs{5'000'000'000LL}};
    expectRoundTrip(f);

    SessionSummary s;
    s.session = f.session;
    s.eligibleCount = 4;
    s.avgFps = Measured<double>::ok(40.0);
    s.onePercentLowFps = Measured<double>::missing(MetricStatus::NotCollected, "fewer than 100 frames");
    expectRoundTrip(s);
    EXPECT_EQ(nlohmann::json(s)["metricConvention"], "percentile_reciprocal");
    EXPECT_TRUE(nlohmann::json(s)["onePercentLowFps"]["value"].is_null());

    Estimate est;
    est.id = newId<EstimateTag>();
    est.status = EstimateStatus::InsufficientEvidence;
    est.reasons = {"no comparable measured sessions"};
    expectRoundTrip(est);
    EXPECT_FALSE(nlohmann::json(est).get<Estimate>().medianFps.has_value());

    CompareResult c;
    c.id = newId<ComparisonTag>();
    c.baselineSession = f.session;
    c.deltas.push_back({"avg_fps", 56.2, 73.6, 17.4, 30.96, ""});
    expectRoundTrip(c);
}

TEST(DtoJson, UnknownEnumValueIsRejected) {
    nlohmann::json j = CaptureStatus{};
    j["state"] = "teleporting";
    EXPECT_THROW(j.get<CaptureStatus>(), std::invalid_argument);
}
