#pragma once
// B4.2: min/max/mean/count bucket downsampling for charts. No smoothing: every bucket keeps its true minimum and maximum
// so a single spike is always visible. Buckets have a fixed width of ceil(window / maxBuckets) ns, so at most
// `maxBuckets` buckets are produced. A bucket with no samples carries null statistics (never 0) and is a gap.
#include "frame_series.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

inline constexpr std::string_view kDownsampleAlgorithm = "downsample/1.0.0";
inline constexpr std::size_t kMaxDownsampleBuckets = 1'000'000;

struct TimedValue {
    std::int64_t tNs = 0;       // session nanoseconds
    double value = 0.0;         // a NaN or infinite value is invalid: counted, never averaged
    bool gapBefore = false;     // a segment gap precedes this sample
};

struct DownsampleRequest {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;     // must exceed startNs; the last bucket includes endNs itself
    std::size_t maxBuckets = 0; // 1 .. kMaxDownsampleBuckets
};

struct Bucket {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;     // exclusive, except for the last bucket
    std::int64_t count = 0;     // valid samples
    std::int64_t invalidCount = 0;
    std::optional<double> min, max, mean;   // null exactly when count == 0
    bool containsGap = false;   // a sample in this bucket follows a segment gap
    bool empty = true;          // no valid sample: the bucket is a gap in the data
};

struct Downsampled {
    std::string algorithm;
    std::int64_t bucketWidthNs = 0;
    std::vector<Bucket> buckets;
    std::int64_t totalCount = 0;        // valid samples placed in a bucket
    std::int64_t invalidCount = 0;      // invalid samples inside the window
    std::int64_t outsideWindow = 0;     // samples that fell outside [start, end]
};
void to_json(nlohmann::json& j, const Downsampled& d);

Result<Downsampled> downsample(const std::vector<TimedValue>& samples, const DownsampleRequest& request);

// Frame times of a series as timed values: each interval at its timestamp; an invalid duration becomes a NaN sample so the
// bucket counts it as invalid rather than hiding it. Frames that are excluded for another reason are still plotted.
std::vector<TimedValue> frameTimedValues(const FrameSeries& series);

Result<Downsampled> downsampleFrameTimes(const FrameSeries& series, const DownsampleRequest& request);

}  // namespace ludoris::analysis
