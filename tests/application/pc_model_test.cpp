// The parts and connections drawn for a PC, from snapshots written here: nothing is read from this machine.
#include "application/pc_model.h"
#include "storage/repositories.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

using namespace ludoris;
using namespace ludoris::application;

constexpr std::int64_t kGiB = 1024LL * 1024 * 1024;

template <class T>
Measured<T> ok(T value) {
    return Measured<T>::ok(std::move(value), {"test", "", "device"});
}

GpuInfo gpu(const std::string& name, const std::string& luid, bool nvidia, bool integrated) {
    GpuInfo g;
    g.name = name;
    g.luid = luid;
    g.isNvidia = nvidia;
    g.integrated = ok(integrated);
    g.selectedForCapture = nvidia && !integrated;
    if (nvidia) {
        g.nvmlIndex = 0;
        g.dedicatedVramBytes = ok<std::int64_t>(16 * kGiB);
        g.pcieCurrent = ok<std::string>("Gen4 x16");
        g.pcieMaximum = ok<std::string>("Gen5 x16");
        g.powerLimitWatts = ok(360.0);
        g.fanCount = ok(3);
    }
    return g;
}

StorageInfo volume(const std::string& letter, int drive, const std::string& bus) {
    StorageInfo v;
    v.volume = letter;
    v.busType = ok(bus);
    v.deviceCapacityBytes = ok<std::int64_t>(2000LL * 1000 * 1000 * 1000);
    if (drive >= 0) v.physicalDriveNumber = ok(drive);
    if (bus == "NVMe") v.linkNegotiated = ok<std::string>("PCIe 4.0 x4");
    return v;
}

DisplayInfo screen(const std::string& luid, const std::string& connection, const std::string& name) {
    DisplayInfo d;
    d.width = 3840;
    d.height = 2160;
    d.refreshHz = ok(143.99);
    d.adapterLuid = luid;
    d.connection = ok(connection);
    if (!name.empty()) d.monitorName = ok(name);
    return d;
}

HardwareSnapshot desktop() {
    HardwareSnapshot s;
    s.formFactor = ok<std::string>("desktop");
    s.cpu.brand = "Fixture CPU 16-Core";
    s.cpu.physicalCores = 16;
    s.cpu.logicalProcessors = 32;
    s.platform.boardManufacturer = ok<std::string>("Fixture");
    s.platform.boardProduct = ok<std::string>("Board X");
    s.platform.memorySlots = {{"A1", false, {}}, {"A2", true, ok<std::int64_t>(32 * kGiB)}, {"B1", false, {}},
                              {"B2", true, ok<std::int64_t>(32 * kGiB)}};
    MemoryModule m;
    m.sizeBytes = ok<std::int64_t>(32 * kGiB);
    m.type = ok<std::string>("DDR5");
    m.configuredSpeedMtPerS = ok(6000);
    s.memory.modules = {m, m};
    s.gpus = {gpu("Fixture GPU", "0x1", true, false)};
    s.storage = {volume("C:", 0, "NVMe"), volume("D:", 0, "NVMe"), volume("E:", 1, "SATA")};
    s.displays = {screen("0x1", "DisplayPort", "Fixture 27")};
    return s;
}

std::vector<const PcComponent*> ofKind(const PcModel& model, PcKind kind) {
    std::vector<const PcComponent*> out;
    for (const auto& c : model.components)
        if (c.kind == kind) out.push_back(&c);
    return out;
}

const PcLink* link(const PcModel& model, const std::string& from, const std::string& to) {
    for (const auto& l : model.links)
        if (l.from == from && l.to == to) return &l;
    return nullptr;
}

TEST(PcModel, OneDesktopGraphicsCard) {
    const auto model = buildPcModel(desktop(), "D:\\Games\\Fixture\\game.exe");
    EXPECT_EQ(model.formFactor, "desktop");
    const auto slots = ofKind(model, PcKind::MemorySlot);
    ASSERT_EQ(slots.size(), 4u);
    EXPECT_TRUE(slots[0]->empty);
    EXPECT_FALSE(slots[1]->empty);
    EXPECT_EQ(slots[1]->title, "32 GB DDR5 memory");
    const auto drives = ofKind(model, PcKind::Drive);
    ASSERT_EQ(drives.size(), 2u) << "two volumes on one drive are one drive";
    EXPECT_TRUE(drives[0]->holdsGame);
    EXPECT_FALSE(drives[1]->holdsGame);
    ASSERT_NE(link(model, "drive0", "cpu"), nullptr);
    EXPECT_EQ(link(model, "drive0", "cpu")->label, "PCIe 4.0 x4");
    EXPECT_EQ(link(model, "drive1", "board")->kind, PcLinkKind::Sata);
    const auto* card = model.find("gpu0");
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->usedForRecording);
    EXPECT_EQ(card->fans, 3);
    EXPECT_EQ(link(model, "gpu0", "cpu")->label, "PCIe 5.0 x16 when busy") << "an idle card runs a lower generation";
    EXPECT_EQ(link(model, "gpu0", "display0")->label, "DisplayPort");
    const auto* psu = model.find("psu");
    ASSERT_NE(psu, nullptr);
    EXPECT_EQ(psu->status, MetricStatus::Unsupported);
    EXPECT_EQ(psu->reason, "Windows does not report the power supply");
    EXPECT_NE(link(model, "psu", "gpu0"), nullptr);
}

TEST(PcModel, TheCardsLinkKeepsTheMeasuredLaneCount) {
    auto s = desktop();
    s.gpus[0].pcieCurrent = ok<std::string>("Gen5 x8");
    EXPECT_EQ(link(buildPcModel(s), "gpu0", "cpu")->label, "PCIe 5.0 x8");
    s.gpus[0].pcieCurrent = ok<std::string>("Gen2 x8");
    EXPECT_EQ(link(buildPcModel(s), "gpu0", "cpu")->label, "PCIe 5.0 x8 when busy");
}

TEST(PcModel, AnIntegratedAdapterHasNoSlotOfItsOwnAndCanDriveADisplay) {
    auto s = desktop();
    s.gpus.push_back(gpu("Processor graphics", "0x2", false, true));
    s.displays = {screen("0x2", "HDMI", "")};
    const auto model = buildPcModel(s);
    const auto* integrated = model.find("gpu1");
    ASSERT_NE(integrated, nullptr);
    EXPECT_TRUE(integrated->integrated);
    EXPECT_EQ(link(model, "gpu1", "cpu"), nullptr);
    EXPECT_EQ(link(model, "psu", "gpu1"), nullptr);
    EXPECT_EQ(link(model, "gpu1", "display0")->label, "HDMI");
    EXPECT_EQ(model.find("display0")->title, "Display 1");
}

TEST(PcModel, ALaptopHasNoPowerSupplyInsideAndItsScreenIsBuiltIn) {
    auto s = desktop();
    s.formFactor = ok<std::string>("laptop");
    s.displays = {screen("0x1", "internal", "")};
    const auto model = buildPcModel(s);
    EXPECT_EQ(model.find("psu"), nullptr);
    EXPECT_EQ(model.find("display0")->title, "Built-in screen");
    EXPECT_EQ(model.find("board")->title, "Laptop mainboard");
}

TEST(PcModel, TwoCardsSixDrivesAndMissingValues) {
    auto s = desktop();
    s.gpus = {gpu("First", "0x1", true, false), gpu("Second", "0x3", true, false)};
    s.gpus[1].selectedForCapture = false;
    s.gpus[1].pcieCurrent = {};
    s.gpus[1].pcieMaximum = {};
    s.gpus[1].fanCount = {};
    s.storage.clear();
    for (int i = 0; i < 6; ++i) s.storage.push_back(volume(std::string(1, static_cast<char>('C' + i)) + ":", i, i < 2 ? "NVMe" : "USB"));
    s.platform = {};
    s.memory.modules.clear();
    const auto model = buildPcModel(s);
    EXPECT_TRUE(model.find("gpu0")->usedForRecording);
    EXPECT_FALSE(model.find("gpu1")->usedForRecording) << "with two NVIDIA cards only the chosen one";
    EXPECT_FALSE(model.find("gpu1")->fans.has_value());
    EXPECT_EQ(link(model, "gpu1", "cpu")->label, "");
    EXPECT_EQ(ofKind(model, PcKind::Drive).size(), 6u);
    EXPECT_EQ(link(model, "drive5", "board")->kind, PcLinkKind::Usb);
    EXPECT_TRUE(ofKind(model, PcKind::MemorySlot).empty());
    EXPECT_NE(model.find("board")->status, MetricStatus::Ok);
    const nlohmann::json j = model;
    EXPECT_TRUE(j["components"][0].contains("kind"));
    for (const auto& c : j["components"])
        if (c["id"] == "gpu1") EXPECT_TRUE(c["fans"].is_null());
}

// A snapshot from before the mainboard was read: its modules are still slots, and nothing is invented.
TEST(PcModel, AnOldSnapshotShowsTheModulesItHad) {
    auto s = desktop();
    s.platform = {};
    const auto model = buildPcModel(s);
    const auto slots = ofKind(model, PcKind::MemorySlot);
    EXPECT_EQ(slots.size(), 2u);
    EXPECT_TRUE(std::none_of(slots.begin(), slots.end(), [](const PcComponent* c) { return c->empty; }));
}

}  // namespace
