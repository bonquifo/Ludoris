// The hardware cards over constructed snapshots. The values are test input, not a measured machine.
#include "application/format.h"
#include "application/hardware_view.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::application;

std::string value(const HardwareCard& card, const std::string& label) {
    for (const auto& [name, text] : card.rows)
        if (name == label) return text;
    ADD_FAILURE() << "no row " << label << " on " << card.kind;
    return {};
}

GpuInfo nvidia(const std::string& key, const std::string& name) {
    GpuInfo gpu;
    gpu.adapterKey = key;
    gpu.name = name;
    gpu.isNvidia = true;
    gpu.nvmlIndex = 0;
    gpu.dedicatedVramBytes = Measured<std::int64_t>::ok(12LL << 30);
    gpu.pcieMaximum = Measured<std::string>::ok("Gen5 x16");
    return gpu;
}

TEST(HardwareViewTest, AMachineThatReportsNothingShowsDashesAndUnknown) {
    const auto view = buildHardwareView(HardwareSnapshot{}, std::nullopt, false);
    ASSERT_EQ(view.cards.size(), 4u);
    EXPECT_EQ(view.cards[0].tag, "Not found");
    EXPECT_EQ(value(view.cards[1], "Cores / threads"), kDash);
    EXPECT_EQ(value(view.cards[1], "L3 cache"), kDash);
    EXPECT_EQ(value(view.cards[2], "Configuration"), kDash);
    EXPECT_EQ(value(view.cards[2], "Transfer rate"), kDash);
    EXPECT_EQ(value(view.cards[2], "Memory channels"), "Unknown");
    EXPECT_EQ(view.cards[3].tag, "Not found");
}

TEST(HardwareViewTest, CardsDescribeTheSnapshot) {
    HardwareSnapshot snapshot;
    snapshot.osBuild = "10.0.26300.1";
    snapshot.gpus = {nvidia("pci:0000:01:00.0", "NVIDIA Test Card")};
    GpuInfo integrated;
    integrated.name = "Integrated graphics";
    GpuInfo software;
    software.name = "Basic Render Driver";
    software.isSoftware = true;
    snapshot.gpus.push_back(integrated);
    snapshot.gpus.push_back(software);
    snapshot.cpu.brand = "Test CPU";
    snapshot.cpu.physicalCores = 16;
    snapshot.cpu.logicalProcessors = 32;
    snapshot.cpu.l3Bytes = Measured<std::int64_t>::ok(32LL << 20);
    snapshot.cpu.l3Bytes.reason = "per instance; 2 instance(s), 64 MiB total";
    MemoryModule module;
    module.sizeBytes = Measured<std::int64_t>::ok(16LL << 30);
    module.type = Measured<std::string>::ok("DDR5");
    module.configuredSpeedMtPerS = Measured<int>::ok(6000);
    snapshot.memory.modules = {module, module};
    snapshot.memory.installedPhysicalBytes = Measured<std::int64_t>::ok(32LL << 30);
    StorageInfo disk;
    disk.volume = "D:";
    disk.busType = Measured<std::string>::ok("NVMe");
    disk.mediaType = Measured<std::string>::ok("SSD");
    disk.deviceCapacityBytes = Measured<std::int64_t>::ok(2000398934016);
    disk.linkMaximum = Measured<std::string>::ok("PCIe 4.0 x4");
    disk.mappingStatus = MetricStatus::Ok;
    disk.volumeSpaceStatus = MetricStatus::Ok;
    disk.volumeFreeBytes = ByteCount(618LL << 30);
    snapshot.storage = {disk};

    const auto view = buildHardwareView(snapshot, std::nullopt, true);
    EXPECT_EQ(view.subtitle, std::string("This PC / Windows 11") + kDot + "NVIDIA graphics");
    EXPECT_EQ(view.cards[0].title, "NVIDIA Test Card");
    EXPECT_EQ(view.cards[0].tag, "Selected");
    EXPECT_EQ(value(view.cards[0], "Video memory"), "12 GB");
    EXPECT_EQ(value(view.cards[0], "Interface capability"), "PCIe 5.0 \xC3\x97""16");
    EXPECT_EQ(view.otherAdapters, "Integrated graphics");
    EXPECT_EQ(value(view.cards[1], "Cores / threads"), "16 / 32");
    EXPECT_EQ(value(view.cards[1], "L3 cache"), "2 \xC3\x97 32 MB");
    EXPECT_EQ(view.cards[2].title, "32 GB DDR5");
    EXPECT_EQ(value(view.cards[2], "Configuration"), "2 \xC3\x97 16 GB");
    EXPECT_EQ(value(view.cards[2], "Transfer rate"), "6,000 MT/s");
    EXPECT_EQ(view.cards[3].kind, "GAME STORAGE");
    EXPECT_EQ(view.cards[3].title, "1.8 TB NVMe SSD");
    EXPECT_EQ(value(view.cards[3], "Link capability"), "PCIe 4.0 \xC3\x97""4");
    EXPECT_EQ(value(view.cards[3], "Available space"), "618 GB");
}

TEST(HardwareViewTest, SeveralNvidiaCardsNeedTheChoiceOfThePlayer) {
    HardwareSnapshot snapshot;
    snapshot.gpus = {nvidia("pci:0000:01:00.0", "First"), nvidia("pci:0000:02:00.0", "Second")};
    const auto undecided = buildHardwareView(snapshot, std::nullopt, false);
    EXPECT_EQ(undecided.cards[0].tag, "Choose one");
    ASSERT_EQ(undecided.nvidiaAdapters.size(), 2u);
    EXPECT_FALSE(undecided.nvidiaAdapters[0].selected || undecided.nvidiaAdapters[1].selected);

    // Less than the boxed figure is shown as it is rather than rounded to a size no card has.
    HardwareSnapshot large;
    large.gpus = {nvidia("pci:0000:01:00.0", "Large")};
    large.gpus[0].dedicatedVramBytes = Measured<std::int64_t>::ok(33750515712);
    EXPECT_EQ(value(buildHardwareView(large, std::nullopt, false).cards[0], "Video memory"), "31.4 GB usable");

    const auto decided = buildHardwareView(snapshot, std::string("pci:0000:02:00.0"), false);
    EXPECT_EQ(decided.cards[0].title, "Second");
    EXPECT_TRUE(decided.nvidiaAdapters[1].selected);
}

}  // namespace
