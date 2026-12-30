#include "inventory/memory_probe.h"
#include "inventory/smbios_parser.h"
#include "smbios_fixtures.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::testing;

namespace {

std::vector<std::uint8_t> twoDimmTable(bool withEmptySlot = false) {
    Type17Spec a;
    a.handle = 0x1100;
    a.locator = "DIMM_A1";
    a.sizeField = 0x4000;  // 16384 MiB
    Type17Spec b = a;
    b.handle = 0x1101;
    b.locator = "DIMM_B1";
    b.partNumber = "CM5U16G56B";
    std::vector<std::vector<std::uint8_t>> parts = {type16(), type17(a), type17(b)};
    if (withEmptySlot) {
        Type17Spec empty;
        empty.handle = 0x1102;
        empty.locator = "DIMM_A2";
        empty.sizeField = 0;
        empty.speed = 0;
        empty.configuredSpeed = 0;
        empty.manufacturer.clear();
        empty.partNumber.clear();
        parts.push_back(type17(empty));
    }
    std::vector<std::uint8_t> out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    const auto end = endOfTable();
    out.insert(out.end(), end.begin(), end.end());
    return out;
}

}  // namespace

TEST(SmbiosParser, WellFormedDdr5TwoDimmTable) {
    const auto data = parseSmbiosStructureTable(twoDimmTable(), 3, 7);
    EXPECT_TRUE(data.complete);
    EXPECT_TRUE(data.warnings.empty());
    ASSERT_EQ(data.arrays.size(), 1u);
    EXPECT_EQ(*data.arrays[0].deviceSlots.value, 4);
    EXPECT_EQ(*data.arrays[0].errorCorrection.value, "None");
    ASSERT_EQ(data.devices.size(), 2u);
    const auto& d = data.devices[0];
    EXPECT_TRUE(d.populated);
    EXPECT_EQ(d.locator, "DIMM_A1");
    EXPECT_EQ(*d.sizeBytes.value, 16384LL * 1024 * 1024);
    EXPECT_EQ(*d.type.value, "DDR5");
    EXPECT_EQ(*d.speedMtPerS.value, 5600);
    EXPECT_EQ(*d.configuredSpeedMtPerS.value, 5600);
    EXPECT_EQ(*d.manufacturer.value, "Contoso Memory");
    EXPECT_EQ(*d.partNumber.value, "CM5U16G56");
    EXPECT_EQ(*d.formFactor.value, "DIMM");
    EXPECT_EQ(data.devices[1].locator, "DIMM_B1");
    EXPECT_EQ(*data.devices[1].partNumber.value, "CM5U16G56B");
}

TEST(SmbiosParser, RawFirmwareTableHeaderIsParsed) {
    auto r = parseSmbiosRawFirmwareTable(rawWrap(twoDimmTable()));
    ASSERT_TRUE(r);
    EXPECT_EQ(r.value().versionMajor, 3);
    EXPECT_EQ(r.value().versionMinor, 7);
    EXPECT_EQ(r.value().devices.size(), 2u);
}

TEST(SmbiosParser, RawBufferShorterThanHeaderIsAnError) {
    for (size_t n = 0; n < 8; ++n) {
        auto r = parseSmbiosRawFirmwareTable(std::vector<std::uint8_t>(n, 0));
        ASSERT_FALSE(r) << "n=" << n;
        EXPECT_EQ(r.error().code, ErrorCode::ParseError);
    }
}

TEST(SmbiosParser, HeaderDeclaringMoreThanWasReturnedIsFlaggedIncomplete) {
    auto raw = rawWrap(twoDimmTable());
    raw.resize(raw.size() - 10);  // drop the tail but keep the declared length
    auto r = parseSmbiosRawFirmwareTable(raw);
    ASSERT_TRUE(r);
    EXPECT_FALSE(r.value().complete);
    EXPECT_FALSE(r.value().warnings.empty());
}

TEST(SmbiosParser, TruncationAtEveryBoundaryNeverCrashesAndNeverInventsData) {
    const auto full = twoDimmTable(true);
    const auto reference = parseSmbiosStructureTable(full, 3, 7);
    ASSERT_EQ(reference.devices.size(), 3u);
    for (size_t n = 0; n < full.size(); ++n) {
        const std::vector<std::uint8_t> prefix(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
        const auto data = parseSmbiosStructureTable(prefix, 3, 7);
        EXPECT_FALSE(data.complete) << "prefix of " << n << " bytes must not look complete";
        EXPECT_LE(data.devices.size(), reference.devices.size());
        // A structure is only accepted when it and its string table fit entirely: every returned device must equal
        // the corresponding device parsed from the complete table.
        for (size_t i = 0; i < data.devices.size(); ++i) {
            EXPECT_EQ(data.devices[i].locator, reference.devices[i].locator) << "n=" << n;
            EXPECT_EQ(data.devices[i].populated, reference.devices[i].populated) << "n=" << n;
            EXPECT_EQ(data.devices[i].sizeBytes.value, reference.devices[i].sizeBytes.value) << "n=" << n;
        }
        if (n > 0) EXPECT_FALSE(data.warnings.empty()) << "n=" << n;
    }
}

TEST(SmbiosParser, OversizedLengthFieldRunsPastTheBufferAndStopsTheWalk) {
    auto bad = type17(Type17Spec{});
    bad[1] = 0xFF;  // formatted area claims 255 bytes
    auto table = concat({type16(), bad});
    const auto data = parseSmbiosStructureTable(table, 3, 7);
    EXPECT_TRUE(data.devices.empty());
    EXPECT_FALSE(data.complete);
    ASSERT_FALSE(data.warnings.empty());
    EXPECT_NE(data.warnings.back().find("truncated"), std::string::npos);
}

TEST(SmbiosParser, LengthSwallowingTheFollowingStructureYieldsNoGarbageDevice) {
    // Length points into the middle of the next structure: the string table that follows is garbage and unterminated
    // or short; the parser must not report invented modules.
    Type17Spec a;
    auto first = type17(a);
    auto second = type17(Type17Spec{});
    first[1] = static_cast<std::uint8_t>(first[1] + 40);  // overlaps into `second`
    auto table = concat({first, second});
    const auto data = parseSmbiosStructureTable(table, 3, 7);
    for (const auto& d : data.devices) {
        // Whatever was parsed must be bounded by the table and carry sanitized printable strings only.
        for (char c : d.locator) EXPECT_TRUE(c >= 0x20 && c < 0x7F);
    }
    EXPECT_LE(data.devices.size(), 2u);
}

TEST(SmbiosParser, LengthBelowTheHeaderSizeStopsTheWalk) {
    for (std::uint8_t len : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{3}}) {
        auto bad = type17(Type17Spec{});
        bad[1] = len;
        const auto data = parseSmbiosStructureTable(concat({type16(), bad, type17(Type17Spec{})}), 3, 7);
        EXPECT_TRUE(data.devices.empty()) << "len=" << int(len);
        EXPECT_FALSE(data.complete);
        EXPECT_FALSE(data.warnings.empty());
    }
}

TEST(SmbiosParser, ZeroLengthStringTableStructureIsHandled) {
    // A type 17 whose declared length is the minimum 0x15 and has the two-NUL empty string set.
    Type17Spec s;
    s.length = 0x15;
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 2, 3);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_EQ(data.devices[0].speedMtPerS.status, MetricStatus::Unsupported) << "speed field is beyond a 0x15-byte structure";
    EXPECT_EQ(data.devices[0].manufacturer.status, MetricStatus::Unsupported);
    EXPECT_TRUE(data.complete);
}

TEST(SmbiosParser, StructureShorterThanTheMinimumIsSkippedWithAWarning) {
    Type17Spec s;
    s.length = 0x10;
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 2, 3);
    EXPECT_TRUE(data.devices.empty());
    ASSERT_FALSE(data.warnings.empty());
    EXPECT_TRUE(data.complete);
}

TEST(SmbiosParser, MissingStringTableTerminatorIsDetected) {
    Type17Spec s;
    s.omitStringTable = true;
    const auto data = parseSmbiosStructureTable(type17(s), 3, 7);
    // The builder still emits the formatted area; with no strings after it the walk must stop.
    EXPECT_TRUE(data.devices.empty());
    EXPECT_FALSE(data.complete);
    ASSERT_FALSE(data.warnings.empty());
    EXPECT_NE(data.warnings.back().find("string table"), std::string::npos);
}

TEST(SmbiosParser, UnterminatedLastStringIsDetected) {
    auto t = type17(Type17Spec{});
    t.pop_back();  // remove the final NUL of the set
    t.pop_back();  // and the NUL that terminates the last string
    const auto data = parseSmbiosStructureTable(t, 3, 7);
    EXPECT_TRUE(data.devices.empty());
    EXPECT_FALSE(data.complete);
}

TEST(SmbiosParser, EmptySlotIsNotPopulatedAndHasNoSizeValue) {
    const auto data = parseSmbiosStructureTable(twoDimmTable(true), 3, 7);
    ASSERT_EQ(data.devices.size(), 3u);
    const auto& e = data.devices[2];
    EXPECT_FALSE(e.populated);
    EXPECT_FALSE(e.sizeBytes.hasValue());
    EXPECT_EQ(e.sizeBytes.status, MetricStatus::NotCollected);
    EXPECT_EQ(e.speedMtPerS.status, MetricStatus::NotCollected) << "speed 0 means unknown, never 0 MT/s";
    EXPECT_EQ(e.manufacturer.status, MetricStatus::NotCollected);
    EXPECT_EQ(e.locator, "DIMM_A2");
}

TEST(SmbiosParser, SizeInExtendedFieldAbove32GiB) {
    Type17Spec s;
    s.sizeField = 0x7FFF;
    s.extendedSizeMiB = 65536;  // 64 GiB
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_TRUE(data.devices[0].populated);
    EXPECT_EQ(*data.devices[0].sizeBytes.value, 64LL * 1024 * 1024 * 1024);
}

TEST(SmbiosParser, ExtendedSizeFieldPointedAtButMissingIsInvalidNotZero) {
    Type17Spec s;
    s.sizeField = 0x7FFF;
    s.length = 0x1B;  // too short to hold the extended size at 0x1C
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 2, 6);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_FALSE(data.devices[0].populated);
    EXPECT_EQ(data.devices[0].sizeBytes.status, MetricStatus::Invalid);
}

TEST(SmbiosParser, KilobyteUnitsAndUnknownSize) {
    Type17Spec kb;
    kb.sizeField = static_cast<std::uint16_t>(0x8000 | 512);  // 512 KiB
    Type17Spec unknown;
    unknown.sizeField = 0xFFFF;
    const auto data = parseSmbiosStructureTable(concat({type17(kb), type17(unknown), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 2u);
    EXPECT_EQ(*data.devices[0].sizeBytes.value, 512LL * 1024);
    EXPECT_FALSE(data.devices[1].sizeBytes.hasValue());
    EXPECT_FALSE(data.devices[1].populated);
}

TEST(SmbiosParser, UnknownMemoryTypeIsUnsupportedNotGuessed) {
    Type17Spec s;
    s.memoryType = 0x77;
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_FALSE(data.devices[0].type.hasValue());
    EXPECT_EQ(data.devices[0].type.status, MetricStatus::Unsupported);
    EXPECT_NE(data.devices[0].type.reason.find("0x77"), std::string::npos);

    Type17Spec fw;
    fw.memoryType = 0x02;  // firmware says Unknown
    const auto data2 = parseSmbiosStructureTable(concat({type17(fw), endOfTable()}), 3, 7);
    EXPECT_EQ(data2.devices[0].type.status, MetricStatus::NotCollected);
}

TEST(SmbiosParser, KnownMemoryTypeNames) {
    EXPECT_EQ(smbiosMemoryTypeName(0x1A), "DDR4");
    EXPECT_EQ(smbiosMemoryTypeName(0x22), "DDR5");
    EXPECT_EQ(smbiosMemoryTypeName(0x23), "LPDDR5");
    EXPECT_TRUE(smbiosMemoryTypeName(0x77).empty());
}

TEST(SmbiosParser, ExtendedSpeedIsUsedWhenSpeedFieldIsFFFF) {
    Type17Spec s;
    s.speed = 0xFFFF;
    s.extendedSpeed = 8400;
    s.configuredSpeed = 0xFFFF;
    s.extendedConfiguredSpeed = 8000;
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_EQ(*data.devices[0].speedMtPerS.value, 8400);
    EXPECT_EQ(*data.devices[0].configuredSpeedMtPerS.value, 8000);
}

TEST(SmbiosParser, StringIndexOutsideTheTableIsInvalid) {
    Type17Spec s;
    s.locatorIndexOverride = 9;
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_TRUE(data.devices[0].locator.empty());
}

TEST(SmbiosParser, NonPrintableBytesAreSanitized) {
    Type17Spec s;
    s.manufacturer = std::string("Ven\x01" "dor\xFF");
    const auto data = parseSmbiosStructureTable(concat({type17(s), endOfTable()}), 3, 7);
    ASSERT_EQ(data.devices.size(), 1u);
    EXPECT_EQ(*data.devices[0].manufacturer.value, "Ven?dor?");
    // Must be valid UTF-8 so JSON serialization can never throw.
    EXPECT_NO_THROW((void)nlohmann::json(*data.devices[0].manufacturer.value).dump());
}

TEST(SmbiosParser, SerialNumberAndAssetTagNeverReachTheMemoryInfoOrItsJson) {
    Result<std::vector<std::uint8_t>> raw = rawWrap(twoDimmTable());
    Result<MemoryCounters> counters = MemoryCounters{};
    std::string note;
    const MemoryInfo info = buildMemoryInfo(counters, raw, note);
    ASSERT_EQ(info.modules.size(), 2u);
    const std::string json = nlohmann::json(info).dump();
    EXPECT_EQ(json.find("SN-SECRET"), std::string::npos);
    EXPECT_EQ(json.find("ASSET-TAG"), std::string::npos);
    EXPECT_NE(json.find("CM5U16G56"), std::string::npos) << "the part number is expected to be present";
}

TEST(SmbiosParser, ChannelModeIsNeverInferredFromModuleCount) {
    Result<std::vector<std::uint8_t>> raw = rawWrap(twoDimmTable());  // two modules: a naive tool would say "dual channel"
    Result<MemoryCounters> counters = MemoryCounters{};
    std::string note;
    const MemoryInfo info = buildMemoryInfo(counters, raw, note);
    EXPECT_FALSE(info.channelMode.hasValue());
    EXPECT_EQ(info.channelMode.status, MetricStatus::NotCollected);
    EXPECT_NE(info.channelMode.reason.find("not verifiable"), std::string::npos);
}

TEST(SmbiosParser, UnavailableSmbiosLeavesModulesEmptyWithANote) {
    Result<std::vector<std::uint8_t>> raw = makeError(ErrorCode::Unsupported, Subsystem::Inventory, "no SMBIOS here");
    Result<MemoryCounters> counters = MemoryCounters{};
    std::string note;
    const MemoryInfo info = buildMemoryInfo(counters, raw, note);
    EXPECT_TRUE(info.modules.empty());
    EXPECT_NE(note.find("unavailable"), std::string::npos);
}

TEST(SmbiosParser, FailedCountersAreMarkedNotZeroFilledAsOk) {
    Result<std::vector<std::uint8_t>> raw = rawWrap(twoDimmTable());
    Result<MemoryCounters> counters = makeError(ErrorCode::Unavailable, Subsystem::Inventory, "counters down", "detail");
    std::string note;
    const MemoryInfo info = buildMemoryInfo(counters, raw, note);
    EXPECT_NE(info.countersStatus, MetricStatus::Ok);
    EXPECT_FALSE(info.countersReason.empty());
}

TEST(SmbiosParser, TheMainboardMakerAndProductAreReadButNeverItsSerialNumber) {
    // Type 2: header, manufacturer, product, version, serial, asset tag.
    std::vector<std::uint8_t> board = {2, 9, 0x00, 0x02, 1, 2, 3, 4, 5};
    appendStrings(board, {"Fixture Boards", "FB-900 Pro", "1.0", "SERIAL-SECRET", "TAG-SECRET"});
    const auto table = concat({board, endOfTable()});
    const auto data = parseSmbiosStructureTable(table, 3, 7);
    ASSERT_TRUE(data.boardProduct.hasValue());
    EXPECT_EQ(*data.boardManufacturer.value, "Fixture Boards");
    EXPECT_EQ(*data.boardProduct.value, "FB-900 Pro");
    const auto platform = buildPlatformInfo(rawWrap(table));
    EXPECT_EQ(nlohmann::json(platform).dump().find("SECRET"), std::string::npos);
}

TEST(SmbiosParser, EverySlotIsListedEmptyOnesIncluded) {
    const auto platform = buildPlatformInfo(rawWrap(twoDimmTable(true)));
    ASSERT_EQ(platform.memorySlots.size(), 3u);
    EXPECT_TRUE(platform.memorySlots[0].populated);
    EXPECT_FALSE(platform.memorySlots[2].populated);
    EXPECT_FALSE(platform.memorySlots[2].sizeBytes.hasValue());
    EXPECT_FALSE(platform.boardProduct.hasValue()) << "no type 2 structure";
}
