#pragma once
// B5 (cross-check): compares the frame-time statistics of a stored Ludoris session with a frame log that the user
// produced with another tool (PresentMon or NVIDIA FrameView). Offline and read-only: it reads the stored session and
// the parsed external log, and changes nothing.
//
// What the result means. Both tools observe the same Present/Display events, so when the two logs cover the same
// gameplay their statistics are expected to agree closely. Agreement is evidence that two independent measurements are
// consistent; it is never presented as ground truth. The result says whether the two logs plausibly cover the same
// window (`sameWindowLikely`); when they do not, the comparison is only indicative.
//
// Statistics on both sides come from the same function (`computeFrameMetrics`, metrics/1.0.0), so any difference is a
// difference in the data, never in the formulas. Unknown values stay Unknown (never 0); a delta whose inputs are
// unknown is null with a reason.
#include "../external/external_frame_log.h"
#include "../metrics/frame_metrics.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis::crosscheck {

inline constexpr std::string_view kCrosscheckSchema = "ludoris.crosscheck/1.0";

// Verdict thresholds (absolute percent difference). Written into every result so a verdict can be reproduced.
struct CrosscheckThresholds {
    double agreeAvgFpsPercent = 2.0;
    double agreeP99Percent = 5.0;
    double closeAvgFpsPercent = 5.0;
    double closeP99Percent = 10.0;
    std::int64_t minIntervals = 10;               // below this on either side: not_comparable
    double sameWindowDurationRatio = 0.10;        // active seconds within 10 % of each other
};

struct MetricDelta {
    Measured<double> ours;
    Measured<double> theirs;
    Measured<double> differencePercent;           // (ours - theirs) / theirs * 100; null when either side is unknown or theirs is 0
};
void to_json(nlohmann::json& j, const MetricDelta& d);

struct DomainComparison {
    FrameDomain domain = FrameDomain::AppFrame;
    FrameMetrics ours;
    FrameMetrics theirs;
    MetricDelta avgFps, p50Ms, p95Ms, p99Ms, low1PercentFps, activeSeconds;
    MetricDelta eligibleFrames;
    // agree | close | differ | not_comparable
    std::string verdict;
    bool sameWindowLikely = false;
    std::vector<std::string> notes;
};
void to_json(nlohmann::json& j, const DomainComparison& c);

struct CrosscheckResult {
    std::string schema = std::string(kCrosscheckSchema);
    std::string algorithm;                         // metrics version used on both sides
    std::string convention;
    std::string externalFormat;
    std::string externalApplicationLabel;          // short label from the external log; never a path
    CrosscheckThresholds thresholds;
    std::vector<DomainComparison> domains;
    std::vector<std::string> domainsOnlyInOurs;
    std::vector<std::string> domainsOnlyInTheirs;
    std::vector<std::string> caveats;              // always includes the "agreement is not ground truth" note
};
void to_json(nlohmann::json& j, const CrosscheckResult& r);

// One domain, pure: our series against the durations of an external series.
Result<DomainComparison> compareDomain(FrameDomain domain, const FrameSeries& ours, const external::TimedSeries& theirs,
                                       const CrosscheckThresholds& thresholds = {});

struct CrosscheckOptions {
    CrosscheckThresholds thresholds;
    // Select one external stream by process id; default: the stream with the most presents.
    std::optional<std::uint64_t> externalProcessId;
    // Select one of our streams by its swap-chain key; default: per domain, the stream with the most frames.
    std::optional<std::string> swapchainKey;
};

// Loads the session's streams, picks one per domain, and compares each domain that both sides have.
Result<CrosscheckResult> crosscheckSession(storage::Connection& db, const SessionId& session, const external::ExternalFrameLog& log,
                                           const CrosscheckOptions& options = {});

}  // namespace ludoris::analysis::crosscheck
