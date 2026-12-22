#include "fakes.h"
#include "inventory/snapshot_json.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::testing;

namespace {

// Every Measured-shaped object (has "status" and "value") must carry null unless its status is "ok".
void expectNoValueWithoutOk(const nlohmann::json& j, const std::string& path, int& measuredSeen) {
    if (j.is_object()) {
        if (j.contains("status") && j.contains("value") && j["status"].is_string()) {
            ++measuredSeen;
            if (j["status"] != "ok") EXPECT_TRUE(j["value"].is_null()) << path << " has status " << j["status"] << " but a value";
            else EXPECT_FALSE(j["value"].is_null()) << path << " is ok but has no value";
        }
        for (auto it = j.begin(); it != j.end(); ++it) expectNoValueWithoutOk(it.value(), path + "/" + it.key(), measuredSeen);
    } else if (j.is_array()) {
        for (size_t i = 0; i < j.size(); ++i) expectNoValueWithoutOk(j[i], path + "[" + std::to_string(i) + "]", measuredSeen);
    }
}

}  // namespace

TEST(SnapshotAssembly, FillsEverySectionFromTheProviders) {
    Fixture f;
    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap);
    const auto& s = snap.value();
    EXPECT_FALSE(s.id.isNil());
    EXPECT_GT(s.collectedUtc.value, 0);
    EXPECT_EQ(s.osBuild, "10.0.26300.1");
    EXPECT_EQ(s.cpu.brand, "Fixture CPU");
    EXPECT_EQ(s.cpu.logicalProcessors, 32);
    EXPECT_EQ(s.memory.totalPhysical.value, 134'813'700'096LL);
    EXPECT_EQ(s.memory.countersStatus, MetricStatus::Ok);
    EXPECT_EQ(s.memory.modules.size(), 2u);
    EXPECT_EQ(s.storage.size(), 1u) << "no game path: all fixed volumes";
    EXPECT_EQ(s.displays.size(), 1u);
    ASSERT_EQ(s.gpus.size(), 2u) << "software adapter excluded";
    EXPECT_EQ(s.gpus[0].adapterKey, "pci:0000:01:00.0");
    EXPECT_EQ(s.gpus[0].mappingQuality, AdapterMappingQuality::ExactPci);
    EXPECT_EQ(*s.gpus[0].driverVersion.value, "999.99") << "NVML driver release for mapped NVIDIA adapters";
    EXPECT_EQ(*s.gpus[0].pcieCurrent.value, "Gen2 x8");
    EXPECT_EQ(*s.gpus[0].pcieMaximum.value, "Gen5 x16");
    EXPECT_EQ(s.driverVersions.at("nvidia.driver"), "999.99");
    EXPECT_EQ(s.driverVersions.at("os.hardware_accelerated_gpu_scheduling"), "enabled (HwSchMode=2)");
    EXPECT_EQ(s.driverVersions.at("gpu.pci:0000:79:00.0.umd"), "32.0.21030.2001");
    EXPECT_EQ(s.capabilityStatuses.size(), capabilityCatalog().size());
    EXPECT_NE(s.freshnessNote.find("SMBIOS"), std::string::npos);
    EXPECT_NE(s.freshnessNote.find("DXGI"), std::string::npos);
    EXPECT_NE(s.freshnessNote.find("1 software adapter"), std::string::npos);
}

TEST(SnapshotAssembly, GamePathRestrictsStorageToThatPathAndSelectionMarksTheAdapter) {
    Fixture f;
    f.storage->fixed = {};  // would yield zero entries if used
    HardwareService svc(f.providers());
    SnapshotOptions o;
    o.gameExecutablePath = std::filesystem::path(L"E:\\Spiele\\\u00C4rger\\game.exe");
    o.selectedAdapterKey = "pci:0000:01:00.0";
    auto snap = svc.snapshot(o);
    ASSERT_TRUE(snap);
    ASSERT_EQ(snap.value().storage.size(), 1u);
    EXPECT_EQ(f.storage->lastPath, L"E:\\Spiele\\\u00C4rger\\game.exe");
    EXPECT_TRUE(snap.value().gpus[0].selectedForCapture);
    EXPECT_FALSE(snap.value().gpus[1].selectedForCapture);
}

TEST(SnapshotAssembly, SelectedKeyThatIsNotPresentIsNotedAndNothingIsSelected) {
    Fixture f;
    HardwareService svc(f.providers());
    SnapshotOptions o;
    o.selectedAdapterKey = "pci:0000:99:00.0";
    auto snap = svc.snapshot(o);
    ASSERT_TRUE(snap);
    for (const auto& g : snap.value().gpus) EXPECT_FALSE(g.selectedForCapture);
    EXPECT_NE(snap.value().freshnessNote.find("pci:0000:99:00.0"), std::string::npos);
}

TEST(SnapshotAssembly, FailingProvidersPropagateStatusesAndNeverFabricateValues) {
    Fixture f;
    f.cpu->result = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "cpu down");
    f.memory->result = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "counters down");
    f.smbios->result = makeError(ErrorCode::Unsupported, Subsystem::Inventory, "no smbios");
    f.display->result = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "display down");
    f.os->result = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "os down");
    auto st = f.storage->fixed.front();
    st.volumeSpaceStatus = MetricStatus::Denied;
    st.volumeSpaceReason = "access denied";
    st.volumeTotalBytes = ByteCount{};
    st.volumeFreeBytes = ByteCount{};
    st.deviceModel = Measured<std::string>::missing(MetricStatus::Denied, "no rights");
    f.storage->fixed = {st};
    f.nvml->info = nvmlMissing();
    f.nvml->deviceList.clear();

    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap) << "a failing section never fails the whole snapshot";
    const auto& s = snap.value();
    EXPECT_TRUE(s.osBuild.empty());
    EXPECT_NE(s.freshnessNote.find("OS version unavailable"), std::string::npos);
    EXPECT_NE(s.freshnessNote.find("CPU information unavailable"), std::string::npos);
    EXPECT_FALSE(s.cpu.l3Bytes.hasValue());
    EXPECT_EQ(s.cpu.l3Bytes.status, MetricStatus::NotCollected);
    EXPECT_NE(s.memory.countersStatus, MetricStatus::Ok);
    EXPECT_TRUE(s.memory.modules.empty());
    EXPECT_TRUE(s.displays.empty());
    EXPECT_NE(s.freshnessNote.find("Displays unavailable"), std::string::npos);
    EXPECT_EQ(s.capabilityStatuses.at("nvml.loaded"), MetricStatus::Unsupported);

    const nlohmann::json j = snapshotToJson(s);
    int measured = 0;
    expectNoValueWithoutOk(j, "", measured);
    EXPECT_GT(measured, 10) << "the walker must actually have inspected Measured values";
    EXPECT_TRUE(j["memory"]["totalPhysical"].is_null()) << "failed memory counters are null, not 0";
    EXPECT_TRUE(j["memory"]["commitLimit"].is_null());
    EXPECT_TRUE(j["storage"][0]["volumeTotalBytes"].is_null()) << "denied volume space is null, not 0";
    EXPECT_TRUE(j["storage"][0]["volumeFreeBytes"].is_null());
    EXPECT_EQ(j["storage"][0]["deviceModel"]["status"], "denied");
    for (const auto& gpu : j["gpus"]) {
        if (gpu["isNvidia"].get<bool>()) {
            EXPECT_EQ(gpu["mappingQuality"], "nvml_unavailable");
            EXPECT_TRUE(gpu["pcieMaximum"]["value"].is_null());
        }
    }
}

TEST(SnapshotAssembly, OkSnapshotHasNoNumericZeroStandingInForAMissingValue) {
    Fixture f;
    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap);
    const nlohmann::json j = snapshotToJson(snap.value());
    int measured = 0;
    expectNoValueWithoutOk(j, "", measured);
    EXPECT_GT(measured, 10);
    EXPECT_EQ(j["memory"]["channelMode"]["status"], "not_collected");
    EXPECT_TRUE(j["memory"]["channelMode"]["value"].is_null());
    EXPECT_EQ(j["cpu"]["microarchitecture"]["status"], "unsupported");
    EXPECT_NE(j["memory"]["totalPhysical"], 0);
}

TEST(SnapshotAssembly, GpuUuidsNeverAppearInExportedJson) {
    Fixture f;
    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap);
    EXPECT_TRUE(snap.value().gpus[0].nvmlUuid.has_value()) << "kept internally";
    const std::string text = snapshotToJson(snap.value()).dump();
    EXPECT_EQ(text.find("GPU-0000"), std::string::npos);
    EXPECT_EQ(text.find("nvmlUuid"), std::string::npos);
    const std::string gpuText = gpuToJson(snap.value().gpus[0]).dump();
    EXPECT_EQ(gpuText.find("GPU-0000"), std::string::npos);
}

TEST(SnapshotAssembly, SerialNumbersFromSmbiosNeverAppearInTheSnapshotJson) {
    Fixture f;
    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap);
    const std::string text = nlohmann::json(snap.value()).dump();
    EXPECT_EQ(text.find("SN-SECRET"), std::string::npos);
    EXPECT_EQ(text.find("ASSET-TAG"), std::string::npos);
}

TEST(SnapshotAssembly, SnapshotJsonRoundTripsThroughTheDtoSchema) {
    Fixture f;
    HardwareService svc(f.providers());
    auto snap = svc.snapshot();
    ASSERT_TRUE(snap);
    const nlohmann::json j = snap.value();
    const auto back = j.get<HardwareSnapshot>();
    EXPECT_EQ(nlohmann::json(back), j);
}

TEST(SnapshotAssembly, ProvidersAreNotCalledRepeatedlyForOneSnapshot) {
    Fixture f;
    HardwareService svc(f.providers());
    ASSERT_TRUE(svc.snapshot());
    EXPECT_EQ(f.nvml->sampleCalls, 1) << "one cheap probe sample per snapshot, not a loop";
    EXPECT_EQ(f.env->pdhQueries.size(), 3u);
}
