// Desktop/laptop classification from hand-built SMBIOS tables and injected battery states.
#include "inventory/form_factor.h"
#include "inventory/smbios_parser.h"
#include "smbios_fixtures.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::inventory;
using namespace ludoris::inventory::testing;

namespace {

// Type 3 (System Enclosure): header, manufacturer string index at 04h, chassis type at 05h (bit 7 = lock present).
std::vector<std::uint8_t> type3(std::uint8_t typeByte) {
    std::vector<std::uint8_t> v{3, 9, 0x00, 0x03, 0, typeByte, 0, 0, 0};
    appendStrings(v, {});
    return v;
}

Measured<bool> battery(bool present) { return Measured<bool>::ok(present, {}); }
Measured<bool> unknownBattery() { return Measured<bool>::missing(MetricStatus::NotCollected, "test", {}); }

TEST(FormFactor, ChassisTypeIsReadWithoutTheLockBit) {
    const auto parsed = parseSmbiosStructureTable(concat({type3(0x8A), endOfTable()}), 3, 7);
    ASSERT_TRUE(parsed.chassisType.has_value());
    EXPECT_EQ(*parsed.chassisType, 10);   // notebook
    EXPECT_FALSE(parseSmbiosStructureTable(concat({endOfTable()}), 3, 7).chassisType.has_value());
}

TEST(FormFactor, TheFirmwareChassisTypeWinsOverABattery) {
    EXPECT_EQ(*formFactorFrom(std::uint8_t{3}, battery(true)).value, "desktop");   // a desktop with a UPS
    EXPECT_EQ(*formFactorFrom(std::uint8_t{10}, battery(false)).value, "laptop");
    EXPECT_EQ(*formFactorFrom(std::uint8_t{31}, unknownBattery()).value, "laptop");
}

TEST(FormFactor, AnUnnamedChassisIsOnlyDecidedWhenThereIsNoBattery) {
    const auto none = formFactorFrom(std::uint8_t{2}, battery(false));   // 2 = unknown
    ASSERT_TRUE(none.hasValue());
    EXPECT_EQ(*none.value, "desktop");
    EXPECT_FALSE(none.reason.empty());
    const auto ambiguous = formFactorFrom(std::nullopt, battery(true));
    EXPECT_FALSE(ambiguous.hasValue());
    EXPECT_EQ(ambiguous.status, MetricStatus::Ambiguous);
    EXPECT_FALSE(formFactorFrom(std::nullopt, unknownBattery()).hasValue());
}

}  // namespace
