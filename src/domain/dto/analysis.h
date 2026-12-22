#pragma once
#include "../conditions.h"
#include "../measured.h"
#include "../units.h"
#include "../uuid.h"
#include "capture.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris {

// Where an observation came from: a file location or a time window / metric selector.
struct EvidenceLocation {
    std::string kind;        // file_offset | rva | time_window | metric_sample | metadata
    nlohmann::json detail;   // kind-specific fields (module, offset, startNs, endNs, channel ...)
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EvidenceLocation, kind, detail)

struct Evidence {
    EvidenceId id;
    std::optional<SessionId> session;
    std::optional<BuildId> build;
    std::string source;          // pe_parser | presentmon | nvml | pdh | win32 | etw | ghidra ...
    std::string sourceVersion;
    MetricScope scope = MetricScope::System;
    EvidenceLocation location;
    nlohmann::json observed;     // observed value; null when status != ok
    MetricStatus status = MetricStatus::Ok;
    std::string method;
    std::string confidenceBasis;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Evidence, id, session, build, source, sourceVersion, scope, location,
                                                observed, status, method, confidenceBasis)

// Categorical confidence, never a probability.
enum class Confidence { Observed, Likely, Possible, Inconclusive, Unavailable };
LUDORIS_ENUM(Confidence, {Confidence::Observed, "observed"}, {Confidence::Likely, "likely"},
             {Confidence::Possible, "possible"}, {Confidence::Inconclusive, "inconclusive"},
             {Confidence::Unavailable, "unavailable"})

enum class Severity { Info, Notice, Warning };
LUDORIS_ENUM(Severity, {Severity::Info, "info"}, {Severity::Notice, "notice"}, {Severity::Warning, "warning"})

struct TimeWindow {
    ElapsedNs start;
    ElapsedNs end;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TimeWindow, start, end)

struct Finding {
    FindingId id;
    SessionId session;
    std::string ruleId;                      // D01..D12
    std::string ruleVersion;
    std::string classification;              // e.g. gpu_limited, mixed, inconclusive
    Severity severity = Severity::Info;
    Confidence confidence = Confidence::Inconclusive;
    std::vector<EvidenceId> evidenceIds;
    std::vector<std::string> alternatives;
    std::string suggestedTest;               // one reversible change
    std::optional<TimeWindow> window;
    double coverage = 0.0;                   // fraction of evaluable windows supporting the finding
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Finding, id, session, ruleId, ruleVersion, classification, severity,
                                                confidence, evidenceIds, alternatives, suggestedTest, window, coverage)

// Frame-statistics result for one stream, one domain, one selection.
struct SessionSummary {
    SessionId session;
    TestConditions conditions;
    FrameDomain domain = FrameDomain::AppFrame;
    std::string metricConvention = "percentile_reciprocal";  // 1% low = 1000 / P99 (ms); labeled everywhere
    std::string algorithmVersion;
    std::int64_t eligibleCount = 0;
    std::int64_t excludedCount = 0;
    double activeSeconds = 0.0;
    Measured<double> avgFps;
    Measured<double> p50Ms;
    Measured<double> p95Ms;
    Measured<double> p99Ms;
    Measured<double> p999Ms;
    Measured<double> onePercentLowFps;
    Measured<double> pointOnePercentLowFps;
    double coverage = 0.0;
    std::vector<FindingId> findings;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SessionSummary, session, conditions, domain, metricConvention,
                                                algorithmVersion, eligibleCount, excludedCount, activeSeconds, avgFps,
                                                p50Ms, p95Ms, p99Ms, p999Ms, onePercentLowFps, pointOnePercentLowFps,
                                                coverage, findings)

enum class EstimateStatus { MeasuredReference, Estimated, InsufficientEvidence, Mismatch };
LUDORIS_ENUM(EstimateStatus, {EstimateStatus::MeasuredReference, "measured_reference"},
             {EstimateStatus::Estimated, "estimated"}, {EstimateStatus::InsufficientEvidence, "insufficient_evidence"},
             {EstimateStatus::Mismatch, "mismatch"})

// An estimate is a separate namespace from measured sessions; it can never be stored as one.
struct Estimate {
    EstimateId id;
    nlohmann::json targetConfig;
    TestConditions conditions;
    std::string method;                       // exact_runs | matched_range | paired_scaling | none
    std::string methodVersion;
    EstimateStatus status = EstimateStatus::InsufficientEvidence;
    std::vector<SessionId> matchedSessions;
    std::vector<SessionId> heldOutSessions;
    int independentRuns = 0;
    std::optional<double> lowFps;
    std::optional<double> medianFps;
    std::optional<double> highFps;
    std::string intervalType;                 // observed_min_max | empirical_p10_p90 | widened_by_holdout
    nlohmann::json holdout;                   // median/worst relative error, residuals
    std::vector<std::string> reasons;         // mismatch/rejection reasons, or the evidence still needed
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Estimate, id, targetConfig, conditions, method, methodVersion, status,
                                                matchedSessions, heldOutSessions, independentRuns, lowFps, medianFps,
                                                highFps, intervalType, holdout, reasons)

struct CompareDelta {
    std::string metric;                       // avg_fps | one_percent_low_fps | p99_ms | hitch_count ...
    std::optional<double> baseline;
    std::optional<double> candidate;
    std::optional<double> absolute;
    std::optional<double> percent;            // absent on a zero denominator, with a reason
    std::string note;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CompareDelta, metric, baseline, candidate, absolute, percent, note)

struct CompareResult {
    ComparisonId id;
    std::optional<SessionId> baselineSession;
    std::optional<SessionId> candidateSession;
    std::optional<EstimateId> candidateEstimate;
    FrameDomain domain = FrameDomain::AppFrame;
    std::vector<CompareDelta> deltas;
    std::vector<std::string> changedConditions;
    std::vector<std::string> caveats;
    bool conditionsComparable = false;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CompareResult, id, baselineSession, candidateSession,
                                                candidateEstimate, domain, deltas, changedConditions, caveats,
                                                conditionsComparable)

}  // namespace ludoris
