#include "live_rate.h"

#include <algorithm>

namespace ludoris::capture {
namespace {

constexpr std::int64_t kWindowNs = 1'000'000'000;
constexpr auto kStale = std::chrono::seconds(3);   // the collector delivers about once a second

}  // namespace

namespace {
template <class Frames>
void keepNewestSecond(Frames& frames) {
    std::int64_t newest = frames.back().elapsedNs;
    for (const auto& f : frames) newest = std::max(newest, f.elapsedNs);
    while (!frames.empty() && frames.front().elapsedNs < newest - kWindowNs) frames.pop_front();
}
}  // namespace

void LiveRate::add(const FrameSample& frame, Time arrived) {
    if (frame.domain == FrameDomain::Displayed) {
        std::lock_guard lock(m_);
        shown_.push_back({frame.elapsed.value, frame.duration.value});
        keepNewestSecond(shown_);
        return;
    }
    if (frame.domain != FrameDomain::AppFrame && frame.domain != FrameDomain::AppPresent) return;
    std::lock_guard lock(m_);
    // app_frame replaces app_present as soon as it is seen; after that the other series is ignored.
    if (!domain_ || (*domain_ == FrameDomain::AppPresent && frame.domain == FrameDomain::AppFrame)) {
        domain_ = frame.domain;
        frames_.clear();
    }
    if (frame.domain != *domain_) return;
    lastArrival_ = arrived;
    frames_.push_back({frame.elapsed.value, frame.duration.value});
    keepNewestSecond(frames_);
}

std::optional<LiveRate::Reading> LiveRate::read(Time now) const {
    std::lock_guard lock(m_);
    if (frames_.empty() || now - lastArrival_ > kStale) return std::nullopt;
    double total = 0;
    for (const Frame& f : frames_) total += f.ms;
    if (!(total > 0)) return std::nullopt;
    const double count = static_cast<double>(frames_.size());
    Reading reading{1000.0 * count / total, total / count, std::nullopt};
    double shownTotal = 0;
    for (const Frame& f : shown_) shownTotal += f.ms;
    if (shownTotal > 0) reading.shownFps = 1000.0 * static_cast<double>(shown_.size()) / shownTotal;
    return reading;
}

void LiveRate::reset() {
    std::lock_guard lock(m_);
    frames_.clear();
    shown_.clear();
    domain_.reset();
}

}  // namespace ludoris::capture
