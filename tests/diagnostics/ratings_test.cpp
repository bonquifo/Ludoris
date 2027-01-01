// Each part against its rating, over SYNTHETIC inputs.
#include "analysis/game/ratings.h"

#include <gtest/gtest.h>

namespace ludoris::analysis::game {
namespace {

using State = HardwareCheck::State;

const HardwareCheck* find(const std::vector<HardwareCheck>& all, const std::string& id) {
    for (const auto& c : all)
        if (c.id == id) return &c;
    return nullptr;
}

RatingInputs modules(std::initializer_list<ModuleRating> list) {
    RatingInputs in;
    in.modules = list;
    return in;
}

TEST(Ratings, NothingMeasuredListsNothing) { EXPECT_TRUE(checkRatings(RatingInputs{}).empty()); }

TEST(Ratings, LinkTextsAreRead) {
    EXPECT_EQ(parseLink("Gen5 x16")->width, 16);
    EXPECT_EQ(parseLink("PCIe 4.0 x4")->generation, 4);
    EXPECT_FALSE(parseLink("unknown"));
}

TEST(Ratings, TheGraphicsLinkIsJudgedOnlyWhileBusy) {
    RatingInputs in;
    in.gpuMaximum = Link{5, 16};
    EXPECT_EQ(find(checkRatings(in), "gpu_link")->state, State::Unknown);
    in.gpuUnderLoad = Link{5, 8};
    in.cpuPcieLanes = 28;
    const auto narrow = checkRatings(in);
    const auto* c = find(narrow, "gpu_link");
    EXPECT_EQ(c->state, State::Below);
    EXPECT_EQ(c->part, "gpu");
    EXPECT_NE(c->text.find("PCIe 5.0 x8 of PCIe 5.0 x16"), std::string::npos);
    EXPECT_NE(c->advice.find("28 lanes"), std::string::npos);
    in.gpuUnderLoad = Link{5, 16};
    EXPECT_EQ(find(checkRatings(in), "gpu_link")->state, State::Ok);
}

TEST(Ratings, MemoryBelowItsRatedSpeedIsSaidAsXOfY) {
    auto in = modules({{"DIMM 1", "P0 CHANNEL A", 5600, 6000}, {"DIMM 1", "P0 CHANNEL B", 5600, 6000}});
    const auto slow = checkRatings(in);
    EXPECT_EQ(find(slow, "memory_speed")->state, State::Below);
    EXPECT_NE(find(slow, "memory_speed")->text.find("5600 MT/s of its rated 6000"), std::string::npos);
    EXPECT_NE(find(slow, "memory_speed")->advice.find("EXPO or XMP"), std::string::npos);

    in = modules({{"DIMM 1", "P0 CHANNEL A", 6000, 4800}, {"DIMM 1", "P0 CHANNEL B", 6000, 4800}});
    in.cpuMemoryMts = 5600;
    const auto fast = checkRatings(in);
    EXPECT_EQ(find(fast, "memory_speed")->state, State::Ok);
    EXPECT_NE(find(fast, "memory_speed")->text.find("above the processor's official 5600"), std::string::npos);

    in = modules({{"DIMM 1", "", std::nullopt, 6000}});
    EXPECT_EQ(find(checkRatings(in), "memory_speed")->state, State::Unknown);
}

TEST(Ratings, ChannelsComeFromTheSlotNamesAndAreNeverAssumed) {
    EXPECT_EQ(memoryChannelOf("DIMM 1", "P0 CHANNEL B"), "B");
    EXPECT_EQ(memoryChannelOf("DIMM_A2", "BANK 1"), "A");
    EXPECT_EQ(memoryChannelOf("Controller1-ChannelA-DIMM0", "BANK 2"), "1A");
    EXPECT_EQ(memoryChannelOf("DIMM 0", "BANK 0"), "");

    auto check = [](RatingInputs in) { return *find(checkRatings(in), "memory_layout"); };
    EXPECT_EQ(check(modules({{"DIMM_A2", "", 6000, 6000}})).state, State::Below);
    EXPECT_EQ(check(modules({{"DIMM_A1", "", 6000, 6000}, {"DIMM_A2", "", 6000, 6000}})).state, State::Below);
    EXPECT_EQ(check(modules({{"DIMM_A2", "", 6000, 6000}, {"DIMM_B2", "", 6000, 6000}})).state, State::Ok);
    EXPECT_EQ(check(modules({{"Controller0-ChannelA-DIMM0", "", 6000, 6000}, {"Controller1-ChannelA-DIMM0", "", 6000, 6000}})).state, State::Ok);
    EXPECT_EQ(check(modules({{"DIMM 0", "BANK 0", 6000, 6000}, {"DIMM 1", "BANK 1", 6000, 6000}})).state, State::Unknown);
}

TEST(Ratings, OnlyTheGamesDriveIsListedWhenItIsAtFullSpeed) {
    RatingInputs in;
    in.drives = {{"C:", false, Link{4, 4}, Link{4, 4}},
                 {"D:", true, Link{4, 4}, Link{4, 4}},
                 {"E:", false, Link{3, 2}, Link{4, 4}},
                 {"F:", false, std::nullopt, std::nullopt}};
    const auto out = checkRatings(in);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].state, State::Ok);
    EXPECT_NE(out[0].text.find("game's drive (D:)"), std::string::npos);
    EXPECT_EQ(out[1].state, State::Below);
    EXPECT_NE(out[1].text.find("Drive E:"), std::string::npos);
}

TEST(Ratings, ScreenPowerLimitBarAndBoost) {
    RatingInputs in;
    in.refreshHz = 60;
    in.maxRefreshHz = 240;
    in.gpuPowerLimitW = 400;
    in.gpuDefaultPowerLimitW = 575;
    in.gpuName = "NVIDIA GeForce RTX 5090";
    in.bar1Bytes = 256.0 * 1024 * 1024;
    in.cpuClockMaxMhz = 4300;
    in.cpuBoostMhz = 5700;
    const auto low = checkRatings(in);
    for (const char* id : {"refresh", "gpu_power_limit", "resizable_bar", "cpu_boost"}) EXPECT_EQ(find(low, id)->state, State::Below) << id;

    in.refreshHz = 239.9;
    in.gpuPowerLimitW = 575;
    in.bar1Bytes = 32.0 * 1024 * 1024 * 1024;
    in.cpuClockMaxMhz = 5500;
    const auto good = checkRatings(in);
    for (const char* id : {"refresh", "gpu_power_limit", "resizable_bar", "cpu_boost"}) EXPECT_EQ(find(good, id)->state, State::Ok) << id;

    in.cpuBoostMhz.reset();
    in.noProcessorFigures = "this processor is not in the table";
    in.gpuName = "NVIDIA GeForce GTX 1080";
    const auto unknown = checkRatings(in);
    EXPECT_EQ(find(unknown, "cpu_boost")->state, State::Unknown);
    EXPECT_NE(find(unknown, "cpu_boost")->text.find("not in the table"), std::string::npos);
    EXPECT_EQ(find(unknown, "resizable_bar"), nullptr);
}

}  // namespace
}  // namespace ludoris::analysis::game
