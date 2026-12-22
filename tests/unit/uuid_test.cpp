#include "domain/uuid.h"
#include "platform/uuid_gen.h"

#include <gtest/gtest.h>

#include <set>

using namespace ludoris;

TEST(Uuid, FormatsLowercase8_4_4_4_12) {
    Uuid u;
    for (std::size_t i = 0; i < 16; ++i) u.bytes[i] = static_cast<std::uint8_t>(0xA0 + i);
    EXPECT_EQ(u.toString(), "a0a1a2a3-a4a5-a6a7-a8a9-aaabacadaeaf");
}

TEST(Uuid, ParseRoundTrip) {
    const auto p = Uuid::parse("123e4567-e89b-42d3-a456-426614174000");
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->toString(), "123e4567-e89b-42d3-a456-426614174000");
}

TEST(Uuid, ParseAcceptsUppercaseButNormalizes) {
    const auto p = Uuid::parse("123E4567-E89B-42D3-A456-426614174000");
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p->toString(), "123e4567-e89b-42d3-a456-426614174000");
}

TEST(Uuid, ParseRejectsMalformed) {
    EXPECT_FALSE(Uuid::parse("").has_value());
    EXPECT_FALSE(Uuid::parse("123e4567e89b42d3a456426614174000").has_value());          // no dashes
    EXPECT_FALSE(Uuid::parse("123e4567-e89b-42d3-a456-42661417400").has_value());       // short
    EXPECT_FALSE(Uuid::parse("123e4567-e89b-42d3-a456-4266141740000").has_value());     // long
    EXPECT_FALSE(Uuid::parse("123e4567-e89b-42d3-a456-42661417400g").has_value());      // bad hex
    EXPECT_FALSE(Uuid::parse("123e4567+e89b-42d3-a456-426614174000").has_value());      // bad separator
    EXPECT_FALSE(Uuid::parse("{123e4567-e89b-42d3-a456-426614174000}").has_value());    // braces
}

TEST(Uuid, NilDetection) {
    Uuid nil;
    EXPECT_TRUE(nil.isNil());
    EXPECT_EQ(nil.toString(), "00000000-0000-0000-0000-000000000000");
    EXPECT_FALSE(newUuid().isNil());
}

TEST(Uuid, GeneratedIsVersion4Variant1) {
    for (int i = 0; i < 100; ++i) {
        const auto s = newUuid().toString();
        EXPECT_EQ(s[14], '4') << s;
        EXPECT_TRUE(s[19] == '8' || s[19] == '9' || s[19] == 'a' || s[19] == 'b') << s;
    }
}

TEST(Uuid, GeneratedAreUnique) {
    std::set<std::string> seen;
    for (int i = 0; i < 5000; ++i) seen.insert(newUuid().toString());
    EXPECT_EQ(seen.size(), 5000u);
}

TEST(Id, TypedIdsAreDistinctTypesAndJsonStrings) {
    const GameId g = newId<GameTag>();
    nlohmann::json j = g;
    ASSERT_TRUE(j.is_string());
    EXPECT_EQ(j.get<GameId>(), g);
    EXPECT_THROW(nlohmann::json("not-a-uuid").get<GameId>(), std::invalid_argument);
    static_assert(!std::is_same_v<GameId, SessionId>);
}
