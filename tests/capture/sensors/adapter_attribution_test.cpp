#include "capture/sensors/adapter_attribution.h"

#include "scripted_sources.h"

#include <gtest/gtest.h>

namespace ludoris::capture {
namespace {

using sensortest::amdIgpu;
using sensortest::nvidiaCard;

constexpr std::uint64_t kRtx = 0x156A2, kOtherNvidia = 0x2A001, kIgpu = 0x1896A, kUnknown = 0x777;

std::vector<AdapterIdentity> machine() {
    return {nvidiaCard("pci:0000:01:00.0", kRtx), amdIgpu("pci:0000:6c:00.0", kIgpu), nvidiaCard("pci:0000:02:00.0", kOtherNvidia)};
}

struct Harness {
    AdapterAttribution attr{machine(), "pci:0000:01:00.0", AttributionOptions{}};
    std::vector<std::string> updates;
    int tick = 0;
    void step(std::vector<EngineActivity> engines) {
        ++tick;
        if (auto u = attr.observe(ElapsedNs{tick * sensortest::kSec}, engines)) updates.emplace_back(toString(u->status));
    }
    void idle() { step({}); }
};

EngineActivity act(std::uint64_t luid, const char* type, double pct) { return EngineActivity{formatCanonicalLuid(luid), type, pct}; }

TEST(AdapterAttributionTest, PendingUntilThreeConsecutiveActiveTicks) {
    Harness h;
    h.step({act(kRtx, "3d", 40)});
    h.step({act(kRtx, "3d", 40)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Pending);
    EXPECT_TRUE(h.updates.empty());
    h.step({act(kRtx, "3d", 40)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Verified);
    ASSERT_EQ(h.updates.size(), 1u);
    EXPECT_EQ(h.updates[0], "verified");
}

TEST(AdapterAttributionTest, VerifiedWhenOnlyTheSelectedAdapterIsActive) {
    Harness h;
    for (int i = 0; i < 5; ++i) h.step({act(kRtx, "3d", 55), act(kRtx, "copy", 3), act(kIgpu, "copy", 5)});   // iGPU copy engine does not count
    EXPECT_EQ(h.attr.status(), AttributionStatus::Verified);
    EXPECT_EQ(h.updates.size(), 1u) << "the status is reported when it changes, not every tick";
}

TEST(AdapterAttributionTest, SubNoiseFloorActivityOnAnotherAdapterDoesNotMakeItAmbiguous) {
    Harness h;
    for (int i = 0; i < 6; ++i) h.step({act(kIgpu, "3d", 90), act(kRtx, "3d", 0.04), act(kRtx, "copy", 0.002)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::NotNvidia) << "0.04 % of 3D time is device-enumeration noise, not rendering";
    const auto fin = h.attr.finalize(ElapsedNs{7 * sensortest::kSec});
    EXPECT_EQ(fin.status, AttributionStatus::NotNvidia);
    EXPECT_FALSE(fin.evidence["adapters_seen"][0]["confirmed_active"].get<bool>() && fin.evidence["adapters_seen"][1]["confirmed_active"].get<bool>());
}

TEST(AdapterAttributionTest, ComputeCountsLikeThreeD) {
    Harness h;
    for (int i = 0; i < 3; ++i) h.step({act(kRtx, "compute_0", 12)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Verified);
}

TEST(AdapterAttributionTest, MismatchWhenAnotherNvidiaAdapterRenders) {
    Harness h;
    for (int i = 0; i < 3; ++i) h.step({act(kOtherNvidia, "3d", 70)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Mismatch);
    const auto fin = h.attr.finalize(ElapsedNs{10 * sensortest::kSec});
    EXPECT_EQ(fin.status, AttributionStatus::Mismatch);
    EXPECT_EQ(fin.evidence["selected_adapter_key"], "pci:0000:01:00.0");
}

TEST(AdapterAttributionTest, NotNvidiaWhenOnlyTheIntegratedGpuRenders) {
    Harness h;
    for (int i = 0; i < 4; ++i) h.step({act(kIgpu, "3d", 35)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::NotNvidia);
    ASSERT_EQ(h.updates.size(), 1u);
    EXPECT_EQ(h.updates[0], "not_nvidia");
}

TEST(AdapterAttributionTest, AmbiguousWhenSelectedAndAnotherAdapterBothRender) {
    Harness h;
    for (int i = 0; i < 3; ++i) h.step({act(kRtx, "3d", 50), act(kIgpu, "3d", 10)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Ambiguous);
}

TEST(AdapterAttributionTest, AmbiguousForAnAdapterTheInventoryDoesNotKnow) {
    Harness h;
    for (int i = 0; i < 3; ++i) h.step({act(kUnknown, "3d", 50)});
    EXPECT_EQ(h.attr.status(), AttributionStatus::Ambiguous);
}

TEST(AdapterAttributionTest, FinalWithNoActivityIsAmbiguousWithAReason) {
    Harness h;
    for (int i = 0; i < 6; ++i) h.idle();
    EXPECT_EQ(h.attr.status(), AttributionStatus::Pending);
    const auto fin = h.attr.finalize(ElapsedNs{7 * sensortest::kSec});
    EXPECT_EQ(fin.status, AttributionStatus::Ambiguous);
    EXPECT_TRUE(fin.evidence["final"].get<bool>());
    EXPECT_NE(fin.evidence["reason"].get<std::string>().find("no 3D or compute"), std::string::npos);
    EXPECT_TRUE(fin.evidence["adapters_seen"].empty());
}

TEST(AdapterAttributionTest, FinalWithoutAnyMeasurementSaysSo) {
    AdapterAttribution a(machine(), "pci:0000:01:00.0");
    const auto fin = a.finalize(ElapsedNs{0});
    EXPECT_EQ(fin.status, AttributionStatus::Ambiguous);
    EXPECT_NE(fin.evidence["reason"].get<std::string>().find("no GPU engine measurements"), std::string::npos);
}

TEST(AdapterAttributionTest, FlappingActivityNeverConfirmsAndStaysPending) {
    Harness h;
    for (int i = 0; i < 20; ++i) {
        if (i % 3 == 2) h.idle();
        else h.step({act(kRtx, "3d", 30)});   // two active ticks, one idle: the streak never reaches three
    }
    EXPECT_EQ(h.attr.status(), AttributionStatus::Pending);
    EXPECT_TRUE(h.updates.empty());
    // At stop the short activity is used, and it is flagged as provisional.
    const auto fin = h.attr.finalize(ElapsedNs{21 * sensortest::kSec});
    EXPECT_EQ(fin.status, AttributionStatus::Verified);
    EXPECT_NE(fin.evidence["reason"].get<std::string>().find("short activity"), std::string::npos);
    EXPECT_FALSE(fin.evidence["adapters_seen"][0]["confirmed_active"].get<bool>());
}

TEST(AdapterAttributionTest, ReevaluationEveryTenTicksCanChangeTheDecision) {
    Harness h;
    for (int i = 0; i < 3; ++i) h.step({act(kRtx, "3d", 50)});   // decided at tick 3: verified
    ASSERT_EQ(h.updates.size(), 1u);
    // The iGPU starts rendering as well; it is confirmed after three ticks but the status is revisited only at tick 13.
    for (int i = 0; i < 9; ++i) h.step({act(kRtx, "3d", 50), act(kIgpu, "3d", 20)});   // ticks 4..12
    EXPECT_EQ(h.attr.status(), AttributionStatus::Verified) << "no re-evaluation before tick 13";
    h.step({act(kRtx, "3d", 50), act(kIgpu, "3d", 20)});   // tick 13
    EXPECT_EQ(h.attr.status(), AttributionStatus::Ambiguous);
    ASSERT_EQ(h.updates.size(), 2u);
    EXPECT_EQ(h.updates[1], "ambiguous");
}

TEST(AdapterAttributionTest, ReevaluationThatAgreesProducesNoUpdate) {
    Harness h;
    for (int i = 0; i < 40; ++i) h.step({act(kRtx, "3d", 50)});
    EXPECT_EQ(h.updates.size(), 1u);
}

TEST(AdapterAttributionTest, EvidenceCarriesPerAdapterAndPerEngineStatistics) {
    Harness h;
    h.step({act(kRtx, "3d", 40), act(kRtx, "copy", 2)});
    h.step({act(kRtx, "3d", 60), act(kRtx, "copy", 0)});
    h.step({act(kRtx, "3d", 0), act(kRtx, "copy", 0)});
    h.step({act(kRtx, "3d", 80)});
    const auto fin = h.attr.finalize(ElapsedNs{5 * sensortest::kSec});
    const auto& ev = fin.evidence;
    EXPECT_EQ(ev["selected_luid"], formatCanonicalLuid(kRtx));
    EXPECT_EQ(ev["ticks_observed"], 4);
    ASSERT_EQ(ev["adapters_seen"].size(), 1u);
    const auto& a = ev["adapters_seen"][0];
    EXPECT_EQ(a["adapter_key"], "pci:0000:01:00.0");
    EXPECT_EQ(a["vendor"], "nvidia");
    EXPECT_TRUE(a["selected"].get<bool>());
    EXPECT_EQ(a["ticks_active"], 3);
    EXPECT_EQ(a["max_consecutive_active_ticks"], 2);
    for (const auto& e : a["engines"]) {
        if (e["engine_type"] == "3d") {
            EXPECT_DOUBLE_EQ(e["peak_percent"].get<double>(), 80.0);
            EXPECT_DOUBLE_EQ(e["avg_percent"].get<double>(), 45.0);   // (40+60+0+80)/4 observed ticks
            EXPECT_EQ(e["ticks_active"], 3);
            EXPECT_TRUE(e["counts_for_attribution"].get<bool>());
        } else {
            EXPECT_EQ(e["engine_type"], "copy");
            EXPECT_FALSE(e["counts_for_attribution"].get<bool>());
        }
    }
    EXPECT_EQ(ev["adapters_known"].size(), 3u);
}

TEST(AdapterAttributionTest, UnknownSelectedKeyNeverVerifies) {
    AdapterAttribution a(machine(), "pci:0000:99:00.0");
    for (int i = 1; i <= 3; ++i) a.observe(ElapsedNs{i * sensortest::kSec}, {act(kRtx, "3d", 50)});
    EXPECT_EQ(a.status(), AttributionStatus::Mismatch) << "the active NVIDIA adapter is not the (unresolvable) selected one";
}

TEST(AdapterAttributionTest, StatusStringsAreStable) {
    EXPECT_EQ(toString(AttributionStatus::Pending), "pending");
    EXPECT_EQ(toString(AttributionStatus::Verified), "verified");
    EXPECT_EQ(toString(AttributionStatus::Mismatch), "mismatch");
    EXPECT_EQ(toString(AttributionStatus::NotNvidia), "not_nvidia");
    EXPECT_EQ(toString(AttributionStatus::Ambiguous), "ambiguous");
}

}  // namespace
}  // namespace ludoris::capture
