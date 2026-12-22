#include "cli/exit_codes.h"
#include "domain/measured.h"
#include "domain/metric_registry.h"
#include "domain/result.h"

#include <gtest/gtest.h>

#include <set>

using namespace ludoris;

namespace {
Result<int> parsePositive(int v) {
    if (v <= 0) return makeError(ErrorCode::ValidationFailed, Subsystem::Domain, "must be positive", "v=" + std::to_string(v));
    return v;
}
Result<int> doubled(int v) {
    LUDORIS_TRY(p, parsePositive(v));
    return p.value() * 2;
}
Status checkBoth(int a, int b) {
    LUDORIS_CHECK(parsePositive(a));
    LUDORIS_CHECK(parsePositive(b));
    return Ok();
}
}  // namespace

TEST(Result, ValueAndErrorPaths) {
    EXPECT_EQ(doubled(4).value(), 8);
    const auto bad = doubled(-1);
    ASSERT_FALSE(bad.ok());
    EXPECT_EQ(bad.error().code, ErrorCode::ValidationFailed);
    EXPECT_EQ(bad.error().technicalDetail, "v=-1");
    EXPECT_EQ(bad.valueOr(99), 99);
}

TEST(Result, StatusPropagation) {
    EXPECT_TRUE(checkBoth(1, 2).ok());
    EXPECT_FALSE(checkBoth(1, 0).ok());
    EXPECT_FALSE(checkBoth(0, 1).ok());
}

TEST(Error, JsonShape) {
    const Error e = makeError(ErrorCode::RightsDenied, Subsystem::Capture, "Capture needs permission.", "exit code 6", false,
                              "Join Performance Log Users.");
    const nlohmann::json j = e;
    EXPECT_EQ(j["code"], "rights_denied");
    EXPECT_EQ(j["subsystem"], "capture");
    EXPECT_EQ(j["message"], "Capture needs permission.");
    EXPECT_EQ(j["detail"], "exit code 6");
    EXPECT_EQ(j["retryable"], false);
    EXPECT_EQ(j["remediation"], "Join Performance Log Users.");
}

TEST(ErrorCode, EveryCodeHasAUniqueStableName) {
    std::set<std::string> names;
    for (const auto& entry : EnumNames<ErrorCode>::table) {
        EXPECT_NE(entry.second, "invalid");
        EXPECT_TRUE(names.insert(std::string(entry.second)).second) << "duplicate " << entry.second;
        EXPECT_EQ(parseEnum<ErrorCode>(entry.second).value(), entry.first);
    }
    EXPECT_EQ(names.size(), 29u);
}

TEST(ExitCodes, EveryErrorCodeMapsToADocumentedExitCode) {
    for (const auto& entry : EnumNames<ErrorCode>::table) {
        const int code = cli::exitCodeFor(entry.first);
        EXPECT_GE(code, 1) << entry.second;
        EXPECT_LE(code, 5) << entry.second;
    }
    EXPECT_EQ(cli::exitCodeFor(ErrorCode::Canceled), cli::kExitCanceled);
    EXPECT_EQ(cli::exitCodeFor(ErrorCode::RightsDenied), cli::kExitUnavailable);
    EXPECT_EQ(cli::exitCodeFor(ErrorCode::ValidationFailed), cli::kExitValidation);
    EXPECT_EQ(cli::exitCodeFor(ErrorCode::DiskFull), cli::kExitIo);
}

TEST(Enum, UnknownStringIsAnErrorNotADefault) {
    EXPECT_THROW(nlohmann::json("bogus").get<MetricStatus>(), std::invalid_argument);
    EXPECT_THROW(nlohmann::json("bogus").get<ErrorCode>(), std::invalid_argument);
    EXPECT_EQ(nlohmann::json("lost").get<MetricStatus>(), MetricStatus::Lost);
}

TEST(Measured, MissingIsNullNotZero) {
    const auto m = Measured<double>::missing(MetricStatus::Unsupported, "NVML does not report this on this GPU", {"nvml", "13.0", "device"});
    EXPECT_FALSE(m.hasValue());
    const nlohmann::json j = m;
    EXPECT_TRUE(j["value"].is_null());
    EXPECT_EQ(j["status"], "unsupported");
    EXPECT_EQ(j["reason"], "NVML does not report this on this GPU");
}

TEST(Measured, OkRoundTripPreservesValueAndSource) {
    const auto m = Measured<std::int64_t>::ok(34'359'738'368LL, {"nvml", "", "device"});  // 32 GiB: needs 64-bit
    const nlohmann::json j = m;
    const auto back = j.get<Measured<std::int64_t>>();
    ASSERT_TRUE(back.hasValue());
    EXPECT_EQ(*back.value, 34'359'738'368LL);
    EXPECT_EQ(back.source.source, "nvml");
}

TEST(Measured, ZeroIsAValidMeasurementDistinctFromMissing) {
    const auto zero = Measured<double>::ok(0.0);
    const auto none = Measured<double>::missing(MetricStatus::NotCollected, "");
    EXPECT_TRUE(zero.hasValue());
    EXPECT_FALSE(none.hasValue());
    EXPECT_EQ(nlohmann::json(zero)["value"], 0.0);
    EXPECT_TRUE(nlohmann::json(none)["value"].is_null());
}

TEST(Measured, OkStatusWithoutValueCannotBeConstructedViaMissing) {
    const auto m = Measured<int>::missing(MetricStatus::Ok, "bug");
    EXPECT_EQ(m.status, MetricStatus::Invalid);
    EXPECT_FALSE(m.hasValue());
}

TEST(Measured, InconsistentJsonIsRejected) {
    EXPECT_THROW(nlohmann::json::parse(R"({"status":"ok","value":null})").get<Measured<int>>(), std::invalid_argument);
    EXPECT_THROW(nlohmann::json::parse(R"({"status":"lost","value":5})").get<Measured<int>>(), std::invalid_argument);
    EXPECT_NO_THROW(nlohmann::json::parse(R"({"status":"denied"})").get<Measured<int>>());
}

TEST(MetricRegistry, IdsAreUniqueAndLookupWorks) {
    std::set<std::string_view> ids;
    for (const auto& m : allMetrics()) {
        EXPECT_TRUE(ids.insert(m.id).second) << "duplicate metric id " << m.id;
        EXPECT_FALSE(m.unit.empty());
        EXPECT_FALSE(m.description.empty());
        EXPECT_EQ(findMetric(m.id), &m);
    }
    EXPECT_EQ(findMetric("no.such.metric"), nullptr);
    ASSERT_NE(findMetric("gpu.util_percent"), nullptr);
    EXPECT_EQ(findMetric("gpu.util_percent")->scope, MetricScope::Device);
    // Board-level readings must never be registered as process scope, and vice versa.
    EXPECT_EQ(findMetric("process.gpu.mem_dedicated_bytes")->scope, MetricScope::Process);
    EXPECT_EQ(findMetric("adapter.gpu.mem_dedicated_bytes")->scope, MetricScope::Device);
}
