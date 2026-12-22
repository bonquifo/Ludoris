#include "inventory/storage_probe.h"
#include "inventory/display_probe.h"
#include "inventory/os_probe.h"
#include "inventory/cpu_arch_table.h"
#include "inventory/text_util.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::inventory;

TEST(StorageLogic, PcieLinkText) {
    EXPECT_EQ(pcieLinkText(4, 4), "PCIe 4.0 x4");
    EXPECT_EQ(pcieLinkText(5, 16), "PCIe 5.0 x16");
    EXPECT_EQ(pcieLinkText(1, 1), "PCIe 1.0 x1");
    EXPECT_TRUE(pcieLinkText(0, 4).empty());
    EXPECT_TRUE(pcieLinkText(99, 4).empty()) << "unknown speed encodings are not guessed";
    EXPECT_TRUE(pcieLinkText(4, 0).empty());
}

TEST(StorageLogic, BusTypeNames) {
    EXPECT_EQ(storageBusTypeName(17), "NVMe");
    EXPECT_EQ(storageBusTypeName(11), "SATA");
    EXPECT_EQ(storageBusTypeName(7), "USB");
    EXPECT_EQ(storageBusTypeName(16), "Storage Spaces");
    EXPECT_TRUE(storageBusTypeName(250).empty());
}

TEST(StorageLogic, ExtentClassification) {
    auto one = classifyDiskExtents({2});
    EXPECT_EQ(one.layout, ExtentLayout::SingleDisk);
    EXPECT_EQ(one.disks, (std::vector<unsigned>{2}));

    auto same = classifyDiskExtents({1, 1, 1});
    EXPECT_EQ(same.layout, ExtentLayout::SingleDiskManyExtents);
    EXPECT_EQ(same.disks, (std::vector<unsigned>{1}));
    EXPECT_NE(same.note.find("3 extents"), std::string::npos);

    auto multi = classifyDiskExtents({3, 0, 3, 5});
    EXPECT_EQ(multi.layout, ExtentLayout::MultipleDisks);
    EXPECT_EQ(multi.disks, (std::vector<unsigned>{0, 3, 5}));
    EXPECT_NE(multi.note.find("no single backing device"), std::string::npos);

    EXPECT_EQ(classifyDiskExtents({}).layout, ExtentLayout::None);
}

TEST(StorageLogic, LongPathPrefixing) {
    EXPECT_EQ(withLongPathPrefix(L"C:\\short\\path"), L"C:\\short\\path");
    const std::wstring longDrive = L"C:\\" + std::wstring(300, L'a');
    EXPECT_EQ(withLongPathPrefix(longDrive), L"\\\\?\\" + longDrive);
    const std::wstring longUnc = L"\\\\server\\share\\" + std::wstring(300, L'b');
    EXPECT_EQ(withLongPathPrefix(longUnc).rfind(L"\\\\?\\UNC\\server\\share", 0), 0u);
    const std::wstring already = L"\\\\?\\C:\\" + std::wstring(300, L'c');
    EXPECT_EQ(withLongPathPrefix(already), already);
}

TEST(DisplayLogic, RefreshFromRational) {
    auto m = refreshFromRational(240016, 1000);
    ASSERT_TRUE(m.hasValue());
    EXPECT_NEAR(*m.value, 240.016, 1e-9);
    EXPECT_NE(m.reason.find("240016/1000"), std::string::npos);
    auto ntsc = refreshFromRational(60000, 1001);
    EXPECT_NEAR(*ntsc.value, 59.94005994, 1e-6);
    EXPECT_FALSE(refreshFromRational(0, 1).hasValue());
    EXPECT_FALSE(refreshFromRational(60, 0).hasValue());
    EXPECT_EQ(refreshFromRational(0, 0).status, MetricStatus::NotCollected);
}

TEST(OsLogic, HagsRegistryInterpretation) {
    EXPECT_EQ(*interpretHwSchMode(2u).value, "enabled (HwSchMode=2)");
    EXPECT_EQ(*interpretHwSchMode(1u).value, "disabled (HwSchMode=1)");
    auto absent = interpretHwSchMode(std::nullopt);
    EXPECT_FALSE(absent.hasValue());
    EXPECT_EQ(absent.status, MetricStatus::NotCollected);
    EXPECT_EQ(interpretHwSchMode(7u).status, MetricStatus::Unsupported);
}

TEST(CpuArchTable, KnownEntriesAndUnknownIsNotGuessed) {
    EXPECT_EQ(*lookupMicroarchitecture("AuthenticAMD", 0x1A, 0x44), "Zen 5 (Granite Ridge)");
    EXPECT_EQ(*lookupMicroarchitecture("AuthenticAMD", 0x19, 0x61), "Zen 4 (Raphael)");
    EXPECT_EQ(*lookupMicroarchitecture("GenuineIntel", 6, 0xB7), "Raptor Lake");
    EXPECT_FALSE(lookupMicroarchitecture("AuthenticAMD", 0x1A, 0xEE).has_value());
    EXPECT_FALSE(lookupMicroarchitecture("GenuineIntel", 6, 0x9E).has_value()) << "0x9E is ambiguous without stepping";
    EXPECT_FALSE(lookupMicroarchitecture("SomeOtherVendor", 6, 0xB7).has_value());
    EXPECT_EQ(kCpuArchTableVersion, "cpu_arch_table v1");
}

TEST(TextUtil, Utf8RoundTripAndTrim) {
    const std::wstring w = L"Spiel \u00C4\u00D6\u00DC \u4E2D\u6587 \U0001F3AE";
    EXPECT_EQ(utf8ToWide(wideToUtf8(w)), w);
    EXPECT_EQ(trimAscii("  abc \t\r\n\0"), "abc");
    EXPECT_EQ(formatLuid(0, 0x156a2), "0x00000000000156a2");
}
