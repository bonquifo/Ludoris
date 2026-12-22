#include "downsample.h"

#include "stat_util.h"

#include <algorithm>
#include <cmath>

namespace ludoris::analysis {

Result<Downsampled> downsample(const std::vector<TimedValue>& samples, const DownsampleRequest& request) {
    if (request.endNs <= request.startNs) {
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The chart window must have a positive length.",
                         "downsample end is not after start");
    }
    if (request.maxBuckets == 0 || request.maxBuckets > kMaxDownsampleBuckets) {
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The bucket count is out of range.",
                         "maxBuckets must be 1.." + std::to_string(kMaxDownsampleBuckets));
    }
    const std::int64_t span = request.endNs - request.startNs;
    if (span <= 0) {  // the subtraction overflowed
        return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The chart window is too long.", "window length overflows int64");
    }
    const std::int64_t buckets = static_cast<std::int64_t>(request.maxBuckets);
    const std::int64_t width = span / buckets + (span % buckets != 0 ? 1 : 0);   // ceil, never zero
    const std::int64_t bucketCount = span / width + 1;                           // the last bucket also holds endNs

    Downsampled out;
    out.algorithm = std::string(kDownsampleAlgorithm);
    out.bucketWidthNs = width;
    out.buckets.resize(static_cast<std::size_t>(bucketCount));
    std::vector<CompensatedSum> sums(out.buckets.size());
    for (std::int64_t i = 0; i < bucketCount; ++i) {
        Bucket& b = out.buckets[static_cast<std::size_t>(i)];
        b.startNs = request.startNs + i * width;
        b.endNs = std::min(request.startNs + (i + 1) * width, request.endNs);
    }
    // When endNs lands exactly on a bucket boundary the extra bucket would hold only that instant; fold it into the previous one.
    const bool foldLast = bucketCount > 1 && span % width == 0;
    if (foldLast) {
        out.buckets.pop_back();
        sums.pop_back();
        out.buckets.back().endNs = request.endNs;
    }
    for (const TimedValue& s : samples) {
        if (s.tNs < request.startNs || s.tNs > request.endNs) {
            ++out.outsideWindow;
            continue;
        }
        std::size_t idx = static_cast<std::size_t>((s.tNs - request.startNs) / width);
        if (idx >= out.buckets.size()) idx = out.buckets.size() - 1;
        Bucket& b = out.buckets[idx];
        if (s.gapBefore) b.containsGap = true;
        if (!std::isfinite(s.value)) {
            ++b.invalidCount;
            ++out.invalidCount;
            continue;
        }
        ++b.count;
        ++out.totalCount;
        b.min = b.min ? std::min(*b.min, s.value) : s.value;
        b.max = b.max ? std::max(*b.max, s.value) : s.value;
        sums[idx].add(s.value);
    }
    for (std::size_t i = 0; i < out.buckets.size(); ++i) {
        Bucket& b = out.buckets[i];
        b.empty = b.count == 0;
        if (!b.empty) b.mean = sums[i].value() / static_cast<double>(b.count);
    }
    return out;
}

std::vector<TimedValue> frameTimedValues(const FrameSeries& series) {
    std::vector<TimedValue> v;
    v.reserve(series.frames().size());
    for (const FrameRecord& f : series.frames()) {
        TimedValue t;
        t.tNs = f.elapsedNs;
        t.value = isValidDuration(f.durationMs) ? f.durationMs : std::nan("");
        t.gapBefore = f.gapBefore;
        v.push_back(t);
    }
    return v;
}

Result<Downsampled> downsampleFrameTimes(const FrameSeries& series, const DownsampleRequest& request) {
    return downsample(frameTimedValues(series), request);
}

void to_json(nlohmann::json& j, const Downsampled& d) {
    j = nlohmann::json::object();
    j["algorithm"] = d.algorithm;
    j["bucket_width_ns"] = d.bucketWidthNs;
    j["total_count"] = d.totalCount;
    j["invalid_count"] = d.invalidCount;
    j["outside_window"] = d.outsideWindow;
    nlohmann::json arr = nlohmann::json::array();
    for (const Bucket& b : d.buckets) {
        nlohmann::json o = {{"start_ns", b.startNs}, {"end_ns", b.endNs}, {"count", b.count}, {"invalid_count", b.invalidCount},
                            {"contains_gap", b.containsGap}, {"empty", b.empty}};
        o["min"] = b.min ? nlohmann::json(*b.min) : nlohmann::json(nullptr);
        o["max"] = b.max ? nlohmann::json(*b.max) : nlohmann::json(nullptr);
        o["mean"] = b.mean ? nlohmann::json(*b.mean) : nlohmann::json(nullptr);
        arr.push_back(std::move(o));
    }
    j["buckets"] = std::move(arr);
}

}  // namespace ludoris::analysis
