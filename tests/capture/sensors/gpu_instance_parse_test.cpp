#include "capture/sensors/adapter_attribution.h"

#include <gtest/gtest.h>

namespace ludoris::capture {
namespace {

TEST(GpuInstanceParseTest, ParsesARealEngineInstanceName) {
    const auto p = parseGpuEngineInstance("pid_1234_luid_0x00000000_0x0001D5C7_phys_0_eng_0_engtype_3D");
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->pid, 1234u);
    EXPECT_EQ(p->luid, "0x000000000001d5c7");
    EXPECT_EQ(p->phys, 0u);
    EXPECT_EQ(p->engine, 0u);
    EXPECT_EQ(p->engineType, "3D");
}

TEST(GpuInstanceParseTest, EngineTypesWithUnderscoresAndDigitsSurvive) {
    const auto p = parseGpuEngineInstance("pid_13280_luid_0x00000000_0x000156A2_phys_0_eng_10_engtype_JPEG_Decode_3");
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->engine, 10u);
    EXPECT_EQ(p->engineType, "JPEG_Decode_3");
    EXPECT_EQ(normalizeEngineType(p->engineType), "jpeg_decode_3");
    const auto compute = parseGpuEngineInstance("pid_7_luid_0x00000001_0x00000002_phys_1_eng_3_engtype_Compute_0");
    ASSERT_TRUE(compute.has_value());
    EXPECT_EQ(compute->luid, "0x0000000100000002");
    EXPECT_EQ(compute->phys, 1u);
    EXPECT_TRUE(isAttributionEngine(normalizeEngineType(compute->engineType)));
}

TEST(GpuInstanceParseTest, RejectsMalformedEngineNames) {
    EXPECT_FALSE(parseGpuEngineInstance(""));
    EXPECT_FALSE(parseGpuEngineInstance("pid_1234"));
    EXPECT_FALSE(parseGpuEngineInstance("pid_x_luid_0x0_0x1_phys_0_eng_0_engtype_3D"));
    EXPECT_FALSE(parseGpuEngineInstance("pid_1_luid_0xZZ_0x1_phys_0_eng_0_engtype_3D"));
    EXPECT_FALSE(parseGpuEngineInstance("pid_1_luid_0x1_0x1_phys_0_eng_0_engtype_"));
    EXPECT_FALSE(parseGpuEngineInstance("pid_1_luid_0x000000001_0x1_phys_0_eng_0_engtype_3D")) << "nine hex digits do not fit a DWORD";
    EXPECT_FALSE(parseGpuEngineInstance("_Total"));
}

TEST(GpuInstanceParseTest, ProcessAndAdapterMemoryInstances) {
    const auto m = parseGpuProcessMemoryInstance("pid_13280_luid_0x00000000_0x000156A2_phys_0");
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->pid, 13280u);
    EXPECT_EQ(m->luid, "0x00000000000156a2");
    EXPECT_FALSE(parseGpuProcessMemoryInstance("pid_13280_luid_0x00000000_0x000156A2_phys_0_eng_0_engtype_3D"));
    const auto a = parseGpuAdapterMemoryInstance("luid_0x00000000_0x0001896A_phys_0");
    ASSERT_TRUE(a.has_value());
    EXPECT_EQ(*a, "0x000000000001896a");
    EXPECT_FALSE(parseGpuAdapterMemoryInstance("pid_1_luid_0x0_0x1_phys_0"));
}

TEST(GpuInstanceParseTest, EveryLuidSpellingNormalizesToTheSameValue) {
    const char* spellings[] = {"0x00000000_0x000156A2", "luid_0x00000000_0x000156A2", "0x00000000000156a2", "00000000000156a2", "0x156A2", "156a2"};
    for (const char* s : spellings) {
        const auto c = canonicalLuid(s);
        ASSERT_TRUE(c.has_value()) << s;
        EXPECT_EQ(*c, "0x00000000000156a2") << s;
    }
    EXPECT_EQ(*canonicalLuid("0x00000001_0x00000002"), "0x0000000100000002");
    EXPECT_FALSE(canonicalLuid(""));
    EXPECT_FALSE(canonicalLuid("0x"));
    EXPECT_FALSE(canonicalLuid("xyz"));
    EXPECT_FALSE(canonicalLuid("0x1_0x2_0x3"));
    EXPECT_FALSE(canonicalLuid("00000000000000000"));   // 17 digits
}

TEST(GpuInstanceParseTest, PdhLuidTokenRoundTrips) {
    EXPECT_EQ(pdhLuidToken("0x00000000000156a2"), "0x00000000_0x000156A2");
    EXPECT_EQ(pdhLuidToken("0x0000000100000002"), "0x00000001_0x00000002");
    EXPECT_EQ(pdhLuidToken("garbage"), "");
    EXPECT_EQ(*canonicalLuid(pdhLuidToken("0x00000000000189b5")), "0x00000000000189b5");
}

TEST(GpuInstanceParseTest, EngineTypeNormalization) {
    EXPECT_EQ(normalizeEngineType("3D"), "3d");
    EXPECT_EQ(normalizeEngineType("Legacy Overlay"), "legacy_overlay");
    EXPECT_EQ(normalizeEngineType("VideoDecode"), "videodecode");
    EXPECT_EQ(normalizeEngineType("  Copy  "), "copy");
    EXPECT_TRUE(isAttributionEngine("3d"));
    EXPECT_TRUE(isAttributionEngine("compute_1"));
    EXPECT_FALSE(isAttributionEngine("copy"));
    EXPECT_FALSE(isAttributionEngine("videodecode"));
    EXPECT_FALSE(isAttributionEngine("vr"));
}

TEST(GpuInstanceParseTest, VendorNames) {
    EXPECT_EQ(vendorName(0x10DE), "nvidia");
    EXPECT_EQ(vendorName(0x1002), "amd");
    EXPECT_EQ(vendorName(0x8086), "intel");
    EXPECT_EQ(vendorName(0x1414), "microsoft");
    EXPECT_EQ(vendorName(0x1234), "unknown");
}

}  // namespace
}  // namespace ludoris::capture
