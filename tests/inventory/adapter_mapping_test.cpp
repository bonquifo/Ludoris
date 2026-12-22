#include "fakes.h"
#include "inventory/adapter_mapping.h"
#include "inventory/dxgi_provider.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::testing;

TEST(PciIdentity, KeyAndLocationFormats) {
    const PciAddress a{0, 0x01, 0x00, 0};
    EXPECT_EQ(pciAdapterKey(a), "pci:0000:01:00.0");
    EXPECT_EQ(pciLocationString(a), "01:00.0");
    EXPECT_EQ(pciBusIdString(a), "00000000:01:00.0");
    EXPECT_EQ(pciAdapterKey(PciAddress{0, 0xAB, 0x1F, 7}), "pci:0000:AB:1F.7");
}

TEST(PciIdentity, ParseNvmlBusIds) {
    auto p = parsePciBusId("00000000:01:00.0");
    ASSERT_TRUE(p);
    EXPECT_EQ(*p, (PciAddress{0, 1, 0, 0}));
    p = parsePciBusId("0000:79:00.0");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->bus, 0x79u);
    p = parsePciBusId("0001:af:1e.3");
    ASSERT_TRUE(p);
    EXPECT_EQ(*p, (PciAddress{1, 0xAF, 0x1E, 3}));
    p = parsePciBusId("01:00.0");
    ASSERT_TRUE(p);
    EXPECT_EQ(*p, (PciAddress{0, 1, 0, 0}));
    for (const char* bad : {"", "garbage", "00000000:01:00", "00000000:01:00.9", "00000000:01:20.0", "zz:01:00.0", "000000000:01:00.0", "1:2:3:4:5.0"})
        EXPECT_FALSE(parsePciBusId(bad)) << bad;
}

TEST(AdapterMapping, ExactPciMatchWins) {
    std::vector<DxgiAdapterInfo> adapters = {nvidiaAdapter(1)};
    const auto m = mapAdaptersToNvml(adapters, nvmlOk(1), {nvmlDevice(0, 1)});
    ASSERT_EQ(m.size(), 1u);
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::ExactPci);
    EXPECT_EQ(m[0].nvmlIndex, 0u);
}

TEST(AdapterMapping, TwoIdenticalCardsAreMappedExactlyByPciNotByOrder) {
    // NVML order is the reverse of the DXGI order; PCI addresses must decide.
    std::vector<DxgiAdapterInfo> adapters = {nvidiaAdapter(0x01), nvidiaAdapter(0x41)};
    const std::vector<NvmlDeviceInfo> devices = {nvmlDevice(0, 0x41), nvmlDevice(1, 0x01)};
    const auto m = mapAdaptersToNvml(adapters, nvmlOk(2), devices);
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::ExactPci);
    EXPECT_EQ(m[0].nvmlIndex, 1u);
    EXPECT_EQ(m[1].quality, AdapterMappingQuality::ExactPci);
    EXPECT_EQ(m[1].nvmlIndex, 0u);
}

TEST(AdapterMapping, TwoSameDeviceCardsWithoutPciProofAreAmbiguous) {
    auto a = nvidiaAdapter(1);
    auto b = nvidiaAdapter(2);
    a.pci.reset();
    b.pci.reset();
    const auto m = mapAdaptersToNvml({a, b}, nvmlOk(2), {nvmlDevice(0, 1), nvmlDevice(1, 2)});
    for (const auto& x : m) {
        EXPECT_EQ(x.quality, AdapterMappingQuality::Ambiguous);
        EXPECT_FALSE(x.nvmlIndex.has_value()) << "no mapping may be claimed";
        EXPECT_FALSE(x.note.empty());
    }
}

TEST(AdapterMapping, PciMismatchFallsBackToUniqueVendorDevice) {
    auto a = nvidiaAdapter(1);
    a.pci.reset();  // D3DKMT failed
    const auto m = mapAdaptersToNvml({a}, nvmlOk(1), {nvmlDevice(0, 1)});
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::VendorDeviceUnique);
    EXPECT_EQ(m[0].nvmlIndex, 0u);
}

TEST(AdapterMapping, NvmlLoadedButListsNoMatchingDevice) {
    const auto m = mapAdaptersToNvml({nvidiaAdapter(1)}, nvmlOk(0), {});
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::NvmlUnavailable);
    EXPECT_FALSE(m[0].nvmlIndex.has_value());
}

TEST(AdapterMapping, NvmlMissingMeansUnavailableForNvidiaAdapters) {
    const auto m = mapAdaptersToNvml({nvidiaAdapter(1), amdAdapter()}, nvmlMissing(), {});
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::NvmlUnavailable);
    EXPECT_NE(m[0].note.find("nvml.dll not found"), std::string::npos);
    EXPECT_EQ(m[1].quality, AdapterMappingQuality::NotNvidia);
}

TEST(AdapterMapping, NonNvidiaAdapterIsNeverMappedEvenIfNvmlHasADevice) {
    const auto m = mapAdaptersToNvml({amdAdapter(1)}, nvmlOk(1), {nvmlDevice(0, 1)});
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::NotNvidia);
    EXPECT_FALSE(m[0].nvmlIndex.has_value());
}

TEST(AdapterMapping, DifferentNvidiaModelsAreUniquePerVendorDevicePair) {
    auto a = nvidiaAdapter(1, "NVIDIA GeForce RTX 5090", 0x2B85);
    auto b = nvidiaAdapter(2, "NVIDIA GeForce RTX 4060", 0x2882);
    a.pci.reset();
    b.pci.reset();
    const auto m = mapAdaptersToNvml({a, b}, nvmlOk(2), {nvmlDevice(0, 2, 0x2882), nvmlDevice(1, 1, 0x2B85)});
    EXPECT_EQ(m[0].quality, AdapterMappingQuality::VendorDeviceUnique);
    EXPECT_EQ(m[0].nvmlIndex, 1u);
    EXPECT_EQ(m[1].quality, AdapterMappingQuality::VendorDeviceUnique);
    EXPECT_EQ(m[1].nvmlIndex, 0u);
}

TEST(AdapterMapping, AdapterKeyFallsBackToLuidOnlyWithoutPci) {
    auto a = nvidiaAdapter(1);
    EXPECT_EQ(adapterKeyFor(a), "pci:0000:01:00.0");
    a.pci.reset();
    EXPECT_EQ(adapterKeyFor(a).rfind("luid:", 0), 0u);
}

TEST(AdapterIdentity, BasicRenderDriverIsRecognizedByIdentityAndName) {
    EXPECT_TRUE(isBasicRenderDriver(0x1414, 0x8C, "anything"));
    EXPECT_TRUE(isBasicRenderDriver(0x9999, 0x1, "Microsoft Basic Render Driver"));
    EXPECT_FALSE(isBasicRenderDriver(0x10DE, 0x2B85, "NVIDIA GeForce RTX 5090"));
    EXPECT_FALSE(isBasicRenderDriver(0x1414, 0x8D, "Hyper-V Video"));
    auto w = warpAdapter();
    w.softwareFlag = false;  // identity alone must still exclude it
    EXPECT_TRUE(w.isSoftware());
}

TEST(AdapterIdentity, UmdVersionFormatting) {
    // 32.0.15.6247 packed as four 16-bit fields
    const long long packed = (32LL << 48) | (0LL << 32) | (15LL << 16) | 6247LL;
    EXPECT_EQ(formatUmdVersion(packed), "32.0.15.6247");
}

TEST(HardwareServiceAdapters, SoftwareAdaptersAreExcludedAndAllNvidiaCardsListed) {
    Fixture f;
    f.dxgi->result = std::vector<DxgiAdapterInfo>{nvidiaAdapter(0x01), warpAdapter(), amdAdapter(), nvidiaAdapter(0x41, "NVIDIA GeForce RTX 4090", 0x2684)};
    f.nvml->info = nvmlOk(2);
    f.nvml->deviceList = {nvmlDevice(0, 0x01), nvmlDevice(1, 0x41, 0x2684)};
    HardwareService svc(f.providers());
    auto list = svc.listAdapters();
    ASSERT_TRUE(list);
    ASSERT_EQ(list.value().size(), 3u) << "software adapter must be excluded";
    int nvidia = 0;
    for (const auto& g : list.value()) {
        EXPECT_FALSE(g.isSoftware);
        EXPECT_NE(g.name, "Microsoft Basic Render Driver");
        if (g.isNvidia) {
            ++nvidia;
            EXPECT_EQ(g.mappingQuality, AdapterMappingQuality::ExactPci);
            EXPECT_TRUE(g.nvmlIndex.has_value());
            EXPECT_TRUE(g.nvmlUuid.has_value()) << "UUID is kept for internal use";
        } else {
            EXPECT_EQ(g.mappingQuality, AdapterMappingQuality::NotNvidia);
            EXPECT_EQ(g.pcieCurrent.status, MetricStatus::Unsupported);
            EXPECT_FALSE(g.pcieCurrent.value.has_value());
        }
    }
    EXPECT_EQ(nvidia, 2) << "every NVIDIA adapter is listed, not only index 0";
}

TEST(HardwareServiceAdapters, ResolveByKeyRebindsAfterLuidChange) {
    Fixture f;
    HardwareService svc(f.providers());
    auto before = svc.resolveAdapterByKey("pci:0000:01:00.0");
    ASSERT_TRUE(before);
    const std::string oldLuid = before.value().luid;
    // Simulate a reboot: LUIDs change, PCI addresses do not.
    auto adapters = f.dxgi->result.value();
    for (auto& a : adapters) a.luid = "0x00000000" + std::string("ABCD") + a.luid.substr(a.luid.size() - 4);
    f.dxgi->result = adapters;
    auto after = svc.resolveAdapterByKey("pci:0000:01:00.0");
    ASSERT_TRUE(after);
    EXPECT_NE(after.value().luid, oldLuid);
    EXPECT_EQ(after.value().adapterKey, "pci:0000:01:00.0");
    EXPECT_EQ(after.value().mappingQuality, AdapterMappingQuality::ExactPci);

    auto missing = svc.resolveAdapterByKey("pci:0000:99:00.0");
    ASSERT_FALSE(missing);
    EXPECT_EQ(missing.error().code, ErrorCode::NotFound);
}

TEST(HardwareServiceAdapters, MappingStatusesWhenNvmlIsMissing) {
    Fixture f;
    f.nvml->info = nvmlMissing();
    f.nvml->deviceList.clear();
    HardwareService svc(f.providers());
    auto list = svc.listAdapters();
    ASSERT_TRUE(list);
    for (const auto& g : list.value()) {
        if (!g.isNvidia) continue;
        EXPECT_EQ(g.mappingQuality, AdapterMappingQuality::NvmlUnavailable);
        EXPECT_EQ(g.pcieMaximum.status, MetricStatus::Unsupported);
        EXPECT_FALSE(g.pcieMaximum.value.has_value());
        EXPECT_FALSE(g.nvmlUuid.has_value());
        EXPECT_EQ(*g.driverVersion.value, "32.0.16.2147") << "falls back to the DXGI UMD version";
    }
}

TEST(HardwareServiceAdapters, DxgiFailureIsAnErrorNotAnEmptyList) {
    Fixture f;
    f.dxgi->result = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "dxgi down");
    HardwareService svc(f.providers());
    auto list = svc.listAdapters();
    ASSERT_FALSE(list);
    EXPECT_EQ(list.error().code, ErrorCode::Unavailable);
}
