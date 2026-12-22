#include "adapter_select.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::renderer;

namespace {
std::vector<AdapterInfo> hostLikeAdapters() {
    // Mirrors this host's shape: the RTX is enumerated first here, the iGPU second, plus the software adapter.
    return {
        {0, "NVIDIA GeForce RTX 5090", kVendorNvidia, 0x2B85, 0x00000000'0001A2B3ull, false, 32ull << 30},
        {1, "AMD Radeon(TM) Graphics", kVendorAmd, 0x13C0, 0x00000000'0001C4D5ull, false, 512ull << 20},
        {2, "Microsoft Basic Render Driver", 0x1414, 0x8C, 0x00000000'0001E6F7ull, true, 0},
    };
}
}  // namespace

TEST(RendererAdapterSelect, VendorFilters) {
    const auto a = hostLikeAdapters();
    AdapterSelector s;
    s.vendor = VendorFilter::Nvidia;
    EXPECT_EQ(selectAdapter(a, s).value().index, 0);
    s.vendor = VendorFilter::Amd;
    EXPECT_EQ(selectAdapter(a, s).value().index, 1);
}

TEST(RendererAdapterSelect, AnyUsesPreferenceOrderAndSkipsSoftware) {
    const auto a = hostLikeAdapters();
    EXPECT_EQ(selectAdapter(a, {}).value().index, 0);
    EXPECT_EQ(selectAdapter(a, {}, {1, 0, 2}).value().index, 1);
    EXPECT_EQ(selectAdapter(a, {}, {2, 1}).value().index, 1);  // software is never auto-picked
}

TEST(RendererAdapterSelect, ExplicitLuidAndIndexAndConflictingVendor) {
    const auto a = hostLikeAdapters();
    AdapterSelector s;
    s.luid = 0x1C4D5;
    EXPECT_EQ(selectAdapter(a, s).value().name, "AMD Radeon(TM) Graphics");
    s.vendor = VendorFilter::Nvidia;
    EXPECT_FALSE(selectAdapter(a, s).ok());
    AdapterSelector byIndex;
    byIndex.index = 2;  // explicit index may pick the software adapter
    EXPECT_TRUE(selectAdapter(a, byIndex).ok());
    byIndex.index = 9;
    EXPECT_EQ(selectAdapter(a, byIndex).error().code, ErrorCode::NotFound);
}

TEST(RendererAdapterSelect, MissingVendorIsAnError) {
    std::vector<AdapterInfo> only = {{0, "NVIDIA GeForce RTX 5090", kVendorNvidia, 1, 5, false, 1}};
    AdapterSelector s;
    s.vendor = VendorFilter::Amd;
    auto r = selectAdapter(only, s);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    EXPECT_FALSE(selectAdapter({}, {}).ok());
}

TEST(RendererAdapterSelect, LuidHexIsFixedWidth) {
    EXPECT_EQ(luidToHex(0x1A2B3ull), "000000000001a2b3");
    EXPECT_EQ(luidToHex(0xFFFFFFFF'00000001ull), "ffffffff00000001");
}
