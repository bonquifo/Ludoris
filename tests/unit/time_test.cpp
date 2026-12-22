#include "domain/time.h"
#include "platform/qpc.h"

#include <gtest/gtest.h>

#include <limits>

using namespace ludoris;

TEST(QpcConversion, TenMegahertzClock) {
    EXPECT_EQ(qpcTicksToNs(10'000'000, 10'000'000).value(), 1'000'000'000);
    EXPECT_EQ(qpcTicksToNs(1, 10'000'000).value(), 100);
    EXPECT_EQ(qpcTicksToNs(0, 10'000'000).value(), 0);
}

TEST(QpcConversion, NegativeDeltasKeepTheirSign) {
    EXPECT_EQ(qpcTicksToNs(-10'000'000, 10'000'000).value(), -1'000'000'000);
    EXPECT_EQ(qpcTicksToNs(-1, 10'000'000).value(), -100);
}

TEST(QpcConversion, TruncatesTowardZero) {
    // 1 tick at 3 Hz = 333333333.33.. ns
    EXPECT_EQ(qpcTicksToNs(1, 3).value(), 333'333'333);
    EXPECT_EQ(qpcTicksToNs(-1, 3).value(), -333'333'333);
}

TEST(QpcConversion, InvalidFrequencyIsAnError) {
    for (std::int64_t f : {std::int64_t{0}, std::int64_t{-1}, std::numeric_limits<std::int64_t>::min()}) {
        const auto r = qpcTicksToNs(100, f);
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.error().code, ErrorCode::InvalidArgument);
    }
}

TEST(QpcConversion, LargeUptimeDoesNotOverflowWhereNaiveMultiplicationWould) {
    // 10 MHz for ~29 years of ticks: ticks * 1e9 overflows int64 (9.2e18) long before the result does.
    constexpr std::int64_t freq = 10'000'000;
    constexpr std::int64_t ticks = 9'000'000'000'000'000LL;  // 9e15 ticks = 9e8 s
    const auto r = qpcTicksToNs(ticks, freq);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value(), 900'000'000LL * 1'000'000'000LL);
}

TEST(QpcConversion, ResultBeyondInt64IsOverflowError) {
    const auto r = qpcTicksToNs(std::numeric_limits<std::int64_t>::max(), 1);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Overflow);
}

TEST(QpcConversion, Int64MinTicksDoesNotInvokeUndefinedBehavior) {
    const auto r = qpcTicksToNs(std::numeric_limits<std::int64_t>::min(), 1'000'000'000LL);
    // magnitude 9223372036854775808 ticks at 1 GHz == same number of ns, which exceeds int64 max by one.
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Overflow);
}

TEST(QpcConversion, MulDivBasics) {
    EXPECT_EQ(mulDivU64(10, 10, 4).value(), 25u);
    EXPECT_FALSE(mulDivU64(1, 1, 0).has_value());
    EXPECT_FALSE(mulDivU64(std::numeric_limits<std::uint64_t>::max(), std::numeric_limits<std::uint64_t>::max(), 1).has_value());
    EXPECT_EQ(mulDivU64(std::numeric_limits<std::uint64_t>::max(), 2, 2).value(), std::numeric_limits<std::uint64_t>::max());
}

TEST(ElapsedSince, BeforeAndAfterOrigin) {
    EXPECT_EQ(elapsedSince(1000, 1000 + 10'000'000, 10'000'000).value().value, 1'000'000'000);
    EXPECT_EQ(elapsedSince(1000, 1000 - 10'000'000, 10'000'000).value().value, -1'000'000'000);
    EXPECT_EQ(elapsedSince(5, 5, 10'000'000).value().value, 0);
}

TEST(ElapsedSince, DetectsTickDifferenceOverflow) {
    const auto r = elapsedSince(std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max(), 10'000'000);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::Overflow);
}

TEST(RealClock, FrequencyIsPositiveAndNowIsMonotonic) {
    EXPECT_GT(QpcClock::frequency(), 0);
    const auto a = QpcClock::now();
    const auto b = QpcClock::now();
    EXPECT_LE(a, b);
}

TEST(RealClock, PairingIsConsistentWithUtcClock) {
    const auto pair = captureClockPairing();
    EXPECT_EQ(pair.qpcFrequency, QpcClock::frequency());
    EXPECT_GE(pair.bracketTicks, 0);
    // The paired UTC must be close to a fresh reading of the system clock (generous bound: 5 s).
    const auto nowUtc = utcNowMicros();
    EXPECT_LT(std::abs(nowUtc - pair.originUtcMicros), 5'000'000);
    // And the QPC origin must be no later than now.
    EXPECT_LE(pair.originQpcTicks, QpcClock::now());
}

TEST(ClockMetadata, JsonRoundTrip) {
    ClockMetadata c;
    c.qpcFrequency = 10'000'000;
    c.originQpcTicks = 123456789012345LL;
    c.originUtcMicros = 1'766'000'000'000'000LL;
    c.bracketTicks = 17;
    const nlohmann::json j = c;
    const auto back = j.get<ClockMetadata>();
    EXPECT_EQ(back.qpcFrequency, c.qpcFrequency);
    EXPECT_EQ(back.originQpcTicks, c.originQpcTicks);  // > 2^32: must survive as 64-bit
    EXPECT_EQ(back.originUtcMicros, c.originUtcMicros);
    EXPECT_EQ(back.bracketTicks, c.bracketTicks);
}
