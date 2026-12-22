#include "fakes.h"
#include "inventory/capability_probes.h"
#include "inventory/capability_registry.h"
#include "inventory/system_capability_environment.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <set>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::testing;

namespace {

const std::vector<std::string>& requiredIds() {
    static const std::vector<std::string> ids = {
        "adapter.nvidia_present", "nvml.loaded", "nvml.utilization", "nvml.memory", "nvml.clocks", "nvml.temperature",
        "nvml.power", "nvml.clock_event_reasons", "nvml.pcie_link", "nvml.pcie_throughput", "nvml.process_memory",
        "pdh.gpu_engine", "pdh.gpu_process_memory", "pdh.physical_disk", "smbios.memory_devices", "storage.link_info",
        "etw.realtime_rights", "frames.presentmon", "etw.detailed_kernel", "etw.cpu_sampling", "deep.ghidra"};
    return ids;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

}  // namespace

TEST(CapabilityCatalog, ContainsExactlyTheRequiredIds) {
    std::set<std::string> catalog;
    for (const auto& t : capabilityCatalog()) catalog.insert(std::string(t.id));
    const std::set<std::string> required(requiredIds().begin(), requiredIds().end());
    EXPECT_EQ(catalog, required);
    EXPECT_EQ(capabilityCatalog().size(), required.size()) << "no duplicate ids";
}

TEST(CapabilityCatalog, ExplainTextExistsForEveryIdAndNeverSuggestsBypassing) {
    static const char* kForbidden[] = {"bypass", "circumvent", "disable antivirus", "turn off antivirus", "disable defender", "disable windows security",
                                       "disable secure boot", "disable driver signature", "test signing", "crack", "patch the", "inject", "hook ", "exploit", "ignore the"};
    for (const auto& id : requiredIds()) {
        const CapabilityText* t = findCapabilityText(id);
        ASSERT_NE(t, nullptr) << id;
        EXPECT_FALSE(t->title.empty()) << id;
        EXPECT_GT(t->meaning.size(), 30u) << id;
        EXPECT_GT(t->remediation.size(), 30u) << id;
        for (const char* bad : kForbidden) {
            EXPECT_EQ(lower(std::string(t->remediation)).find(bad), std::string::npos) << id << " remediation contains '" << bad << "'";
            EXPECT_EQ(lower(std::string(t->meaning)).find(bad), std::string::npos) << id << " meaning contains '" << bad << "'";
        }
    }
    EXPECT_EQ(findCapabilityText("not.a.capability"), nullptr);
}

TEST(CapabilityProbes, EveryIdGetsAStatusAndReasonInCatalogOrder) {
    Fixture f;
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    ASSERT_EQ(reg.all().size(), requiredIds().size());
    for (size_t i = 0; i < capabilityCatalog().size(); ++i) EXPECT_EQ(reg.all()[i].id, capabilityCatalog()[i].id);
    for (const auto& c : reg.all()) {
        EXPECT_FALSE(c.reason.empty()) << c.id;
        EXPECT_GT(c.probedAtUtc.value, 0) << c.id;
        if (c.status != MetricStatus::Ok) EXPECT_FALSE(c.remediation.empty()) << c.id << " is not ok and must say what the user can do";
        else EXPECT_TRUE(c.remediation.empty()) << c.id;
    }
}

TEST(CapabilityProbes, AllNvmlCapabilitiesAreOkWhenEverythingIsAvailable) {
    Fixture f;
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    for (const char* id : {"adapter.nvidia_present", "nvml.loaded", "nvml.utilization", "nvml.memory", "nvml.clocks", "nvml.temperature", "nvml.power",
                           "nvml.clock_event_reasons", "nvml.pcie_link", "nvml.pcie_throughput", "nvml.process_memory", "smbios.memory_devices", "storage.link_info"})
        EXPECT_EQ(reg.find(id)->status, MetricStatus::Ok) << id << ": " << reg.find(id)->reason;
    EXPECT_GE(f.nvml->sampleCalls, 1) << "the capability probe calls sample once on the selected device";
}

TEST(CapabilityProbes, EachNvmlCapabilityReflectsItsOwnChannels) {
    Fixture f;
    f.nvml->sampleValue.at(GpuMetric::PowerMw) = Measured<double>::missing(MetricStatus::Unsupported, "no power telemetry");
    f.nvml->sampleValue.at(GpuMetric::MemUsedBytes) = Measured<double>::missing(MetricStatus::Denied, "driver refuses");
    f.nvml->sampleValue.at(GpuMetric::PcieRxKbPerS) = Measured<double>::missing(MetricStatus::Lost, "gpu lost");
    f.nvml->processMemory = Measured<bool>::missing(MetricStatus::Unsupported, "WDDM does not report it");
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("nvml.power")->status, MetricStatus::Unsupported);
    EXPECT_EQ(reg.find("nvml.memory")->status, MetricStatus::Denied);
    EXPECT_EQ(reg.find("nvml.pcie_throughput")->status, MetricStatus::Lost);
    EXPECT_EQ(reg.find("nvml.process_memory")->status, MetricStatus::Unsupported);
    EXPECT_NE(reg.find("nvml.memory")->reason.find("gpu.mem_used_bytes"), std::string::npos);
    EXPECT_EQ(reg.find("nvml.temperature")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("nvml.utilization")->status, MetricStatus::Ok);
}

TEST(CapabilityProbes, NvmlMissingMakesEveryNvmlCapabilityUnavailableWithoutSampling) {
    Fixture f;
    f.nvml->info = nvmlMissing();
    f.nvml->deviceList.clear();
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("adapter.nvidia_present")->status, MetricStatus::Ok);
    for (const auto& c : reg.all()) {
        if (c.id.rfind("nvml.", 0) != 0) continue;
        EXPECT_EQ(c.status, MetricStatus::Unsupported) << c.id;
        EXPECT_NE(c.reason.find("nvml.dll not found"), std::string::npos) << c.id;
    }
    EXPECT_EQ(f.nvml->sampleCalls, 0);
}

TEST(CapabilityProbes, NoNvidiaAdapterMeansUnsupportedNotOk) {
    Fixture f;
    f.dxgi->result = std::vector<DxgiAdapterInfo>{amdAdapter()};
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("adapter.nvidia_present")->status, MetricStatus::Unsupported);
    EXPECT_EQ(reg.find("nvml.utilization")->status, MetricStatus::Unsupported);
}

TEST(CapabilityProbes, SelectedAdapterDecidesWhichNvmlDeviceIsProbed) {
    Fixture f;
    f.dxgi->result = std::vector<DxgiAdapterInfo>{nvidiaAdapter(1), nvidiaAdapter(0x41)};
    f.nvml->info = nvmlOk(2);
    f.nvml->deviceList = {nvmlDevice(0, 1), nvmlDevice(1, 0x41)};
    // Device index 1 (bus 0x41) has a broken power sensor; device 0 is fine.
    struct SwitchingNvml final : INvmlProvider {
        FakeNvml* inner;
        unsigned lastIndex = 99;
        NvmlRuntimeInfo runtime() override { return inner->runtime(); }
        std::vector<NvmlDeviceInfo> devices() override { return inner->devices(); }
        Result<NvmlSample> sample(unsigned i, const NvmlSampleOptions&) override {
            lastIndex = i;
            NvmlSample s = inner->sampleValue;
            if (i == 1) s.at(GpuMetric::PowerMw) = Measured<double>::missing(MetricStatus::Unsupported, "card 2 has no power sensor");
            return s;
        }
        Measured<bool> probeProcessMemory(unsigned i) override { return inner->probeProcessMemory(i); }
    };
    auto sw = std::make_shared<SwitchingNvml>();
    sw->inner = f.nvml.get();
    auto providers = f.providers();
    providers.nvml = sw;
    HardwareService svc(providers);
    SnapshotOptions o;
    o.selectedAdapterKey = "pci:0000:41:00.0";
    EXPECT_EQ(svc.probeCapabilities(o).find("nvml.power")->status, MetricStatus::Unsupported);
    EXPECT_EQ(sw->lastIndex, 1u);
    EXPECT_EQ(svc.probeCapabilities().find("nvml.power")->status, MetricStatus::Ok) << "default: first mapped NVIDIA adapter";
    EXPECT_EQ(sw->lastIndex, 0u);
}

TEST(CapabilityProbes, PdhIsQueriedWithEnglishNamesAndWildcardInstances) {
    Fixture f;
    HardwareService svc(f.providers());
    (void)svc.probeCapabilities();
    std::set<std::string> q(f.env->pdhQueries.begin(), f.env->pdhQueries.end());
    EXPECT_TRUE(q.count("GPU Engine/Utilization Percentage"));
    EXPECT_TRUE(q.count("GPU Process Memory/Dedicated Usage"));
    EXPECT_TRUE(q.count("PhysicalDisk/Disk Read Bytes/sec"));
    EXPECT_EQ(f.env->pdhQueries.size(), 3u) << "each counter is probed once, never in a loop";
    EXPECT_EQ(pdhWildcardPath("GPU Engine", "Utilization Percentage"), L"\\GPU Engine(*)\\Utilization Percentage");
}

TEST(CapabilityProbes, PdhOutcomesPropagate) {
    Fixture f;
    f.env->pdh = ProbeOutcome{MetricStatus::Denied, "access denied by Windows"};
    HardwareService svc(f.providers());
    const auto reg = svc.probeCapabilities();
    for (const char* id : {"pdh.gpu_engine", "pdh.gpu_process_memory", "pdh.physical_disk"}) {
        EXPECT_EQ(reg.find(id)->status, MetricStatus::Denied) << id;
        EXPECT_EQ(reg.find(id)->reason, "access denied by Windows");
    }
}

TEST(CapabilityProbes, EtwRightsDeniedWithoutElevationOrPerformanceLogUsers) {
    Fixture f;  // default token: nothing granted
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("etw.realtime_rights")->status, MetricStatus::Denied);
    EXPECT_EQ(reg.find("etw.detailed_kernel")->status, MetricStatus::Denied);
    EXPECT_EQ(reg.find("etw.cpu_sampling")->status, MetricStatus::Denied);
    EXPECT_EQ(reg.find("frames.presentmon")->status, MetricStatus::Denied) << "binary fine, rights missing";
    EXPECT_NE(reg.find("frames.presentmon")->reason.find("Performance Log Users"), std::string::npos);
}

TEST(CapabilityProbes, PerformanceLogUsersMembershipGrantsRealtimeButNotKernelOrSampling) {
    Fixture f;
    TokenFacts t;
    t.performanceLogUsersMember = true;
    f.env->token = t;
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("etw.realtime_rights")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("frames.presentmon")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("etw.detailed_kernel")->status, MetricStatus::Denied);
    EXPECT_EQ(reg.find("etw.cpu_sampling")->status, MetricStatus::Denied);
}

TEST(CapabilityProbes, ElevationAndProfilePrivilege) {
    Fixture f;
    TokenFacts t;
    t.elevated = true;
    t.systemProfilePrivilegePresent = true;
    f.env->token = t;
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    for (const char* id : {"etw.realtime_rights", "etw.detailed_kernel", "etw.cpu_sampling", "frames.presentmon"})
        EXPECT_EQ(reg.find(id)->status, MetricStatus::Ok) << id;
}

TEST(CapabilityProbes, PresentMonBinaryProblemsWinOverRights) {
    Fixture f;
    TokenFacts t;
    t.elevated = true;
    f.env->token = t;
    f.env->presentMon = ProbeOutcome{MetricStatus::Invalid, "SHA-256 does not match the lock file"};
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("frames.presentmon")->status, MetricStatus::Invalid);
    EXPECT_NE(reg.find("frames.presentmon")->reason.find("SHA-256"), std::string::npos);
    EXPECT_NE(reg.find("frames.presentmon")->reason.find("tracing rights"), std::string::npos) << "the rights result is always recorded";
}

TEST(CapabilityProbes, TokenFailureIsInvalidNotAssumedGranted) {
    Fixture f;
    f.env->token = makeError(ErrorCode::IoError, Subsystem::Platform, "token unreadable");
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("etw.realtime_rights")->status, MetricStatus::Invalid);
    EXPECT_EQ(reg.find("etw.detailed_kernel")->status, MetricStatus::Invalid);
}

TEST(CapabilityProbes, SmbiosAndStorageStatusesFollowTheirProviders) {
    Fixture f;
    f.smbios->result = makeError(ErrorCode::Unsupported, Subsystem::Inventory, "no SMBIOS");
    auto st = f.storage->pathResult.value();
    st.linkNegotiated = Measured<std::string>::missing(MetricStatus::Unsupported, "SATA has no PCIe link");
    st.linkMaximum = st.linkNegotiated;
    f.storage->pathResult = st;
    HardwareService svc(f.providers());
    auto reg = svc.probeCapabilities();
    EXPECT_EQ(reg.find("smbios.memory_devices")->status, MetricStatus::Unsupported);
    EXPECT_EQ(reg.find("storage.link_info")->status, MetricStatus::Unsupported);
    EXPECT_EQ(reg.find("storage.link_info")->reason, "SATA has no PCIe link");
}

TEST(CapabilityProbes, StoragePathComesFromTheOptionsWhenGiven) {
    Fixture f;
    HardwareService svc(f.providers());
    SnapshotOptions o;
    o.gameExecutablePath = std::filesystem::path(L"D:\\Games\\\u00DCberspiel\\game.exe");
    (void)svc.probeCapabilities(o);
    EXPECT_EQ(f.storage->lastPath, L"D:\\Games\\\u00DCberspiel\\game.exe");
}

TEST(CapabilityExplain, ReturnsMeaningStatusReasonAndRemediation) {
    Fixture f;
    HardwareService svc(f.providers());
    auto e = svc.explainUnavailable("etw.realtime_rights");
    ASSERT_TRUE(e);
    EXPECT_EQ(e.value().id, "etw.realtime_rights");
    EXPECT_EQ(e.value().status, MetricStatus::Denied);
    EXPECT_FALSE(e.value().title.empty());
    EXPECT_FALSE(e.value().meaning.empty());
    EXPECT_NE(e.value().reason.find("Performance Log Users"), std::string::npos);
    EXPECT_NE(e.value().remediation.find("never"), std::string::npos) << "states that Ludoris does not change rights itself";
}

TEST(CapabilityExplain, EveryCatalogIdIsExplainable) {
    Fixture f;
    HardwareService svc(f.providers());
    for (const auto& id : requiredIds()) {
        auto e = svc.explainUnavailable(id);
        ASSERT_TRUE(e) << id;
        EXPECT_FALSE(e.value().meaning.empty());
        EXPECT_FALSE(e.value().reason.empty());
    }
}

TEST(CapabilityExplain, UnknownIdIsNotFound) {
    Fixture f;
    HardwareService svc(f.providers());
    auto e = svc.explainUnavailable("nvml.made_up");
    ASSERT_FALSE(e);
    EXPECT_EQ(e.error().code, ErrorCode::NotFound);
}

TEST(CapabilityRegistryContainer, SetReplacesAndStatusesMap) {
    CapabilityRegistry r;
    Capability c;
    c.id = "x";
    c.status = MetricStatus::Denied;
    r.set(c);
    c.status = MetricStatus::Ok;
    r.set(c);
    ASSERT_EQ(r.all().size(), 1u);
    EXPECT_EQ(r.statuses().at("x"), MetricStatus::Ok);
    EXPECT_EQ(r.find("y"), nullptr);
}
