#include "stream_registry.h"

#include <algorithm>

namespace ludoris::capture::presentmon {

std::string_view toString(RecommendationStatus s) {
    switch (s) {
        case RecommendationStatus::NoStreams: return "no_streams";
        case RecommendationStatus::Insufficient: return "insufficient";
        case RecommendationStatus::Recommended: return "recommended";
        case RecommendationStatus::Ambiguous: return "ambiguous";
    }
    return "invalid";
}

void to_json(nlohmann::json& j, const StreamInfo& s) {
    j = nlohmann::json{{"key", s.key},
                       {"pid", s.pid},
                       {"swapchain", s.swapChain},
                       {"runtime", s.runtime},
                       {"total_presents", s.totalPresents},
                       {"sustained_presents", s.sustainedPresents},
                       {"dropped_presents", s.droppedPresents},
                       {"first_qpc", s.firstQpc},
                       {"last_qpc", s.lastQpc}};
}

void to_json(nlohmann::json& j, const StreamRecommendation& r) {
    j = nlohmann::json{{"status", std::string(toString(r.status))}, {"candidates", r.candidates}, {"reason", r.reason}};
    j["stream"] = r.streamKey ? nlohmann::json(*r.streamKey) : nlohmann::json(nullptr);
}

std::string StreamRegistry::makeKey(std::uint32_t pid, const std::string& swapChain) { return std::to_string(pid) + ":" + swapChain; }

void StreamRegistry::observePresent(std::uint32_t pid, const std::string& swapChain, const std::string& runtime, std::int64_t qpc, bool dropped) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = makeKey(pid, swapChain);
    auto it = entries_.find(key);
    if (it == entries_.end()) {
        Entry e;
        e.info.key = key;
        e.info.pid = pid;
        e.info.swapChain = swapChain;
        e.info.firstQpc = qpc;
        it = entries_.emplace(key, std::move(e)).first;
    }
    Entry& e = it->second;
    if (e.info.runtime.empty()) e.info.runtime = runtime;
    ++e.info.totalPresents;
    if (dropped) ++e.info.droppedPresents;
    e.info.firstQpc = std::min(e.info.firstQpc, qpc);
    e.info.lastQpc = std::max(e.info.lastQpc, qpc);
    const std::int64_t second = qpc / frequency_;
    ++e.perSecond[second];
    if (!haveNewest_ || second > newestSecond_) {
        newestSecond_ = second;
        haveNewest_ = true;
    }
    const std::int64_t horizon = newestSecond_ - 2LL * options_.windowSeconds;
    e.perSecond.erase(e.perSecond.begin(), e.perSecond.lower_bound(horizon));
}

std::vector<StreamInfo> StreamRegistry::streamsLocked() const {
    std::vector<StreamInfo> out;
    out.reserve(entries_.size());
    for (const auto& [key, e] : entries_) {
        StreamInfo info = e.info;
        std::uint64_t sustained = 0;
        for (auto it = e.perSecond.upper_bound(newestSecond_ - options_.windowSeconds); it != e.perSecond.end(); ++it) sustained += it->second;
        info.sustainedPresents = sustained;
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const StreamInfo& a, const StreamInfo& b) {
        if (a.sustainedPresents != b.sustainedPresents) return a.sustainedPresents > b.sustainedPresents;
        if (a.totalPresents != b.totalPresents) return a.totalPresents > b.totalPresents;
        return a.key < b.key;
    });
    return out;
}

std::vector<StreamInfo> StreamRegistry::streams() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return streamsLocked();
}

StreamRecommendation StreamRegistry::recommendLocked() const {
    StreamRecommendation r;
    const auto all = streamsLocked();
    if (all.empty()) {
        r.reason = "no presentation streams have been seen yet";
        return r;
    }
    const StreamInfo& top = all.front();
    if (top.sustainedPresents < options_.minSustainedPresents) {
        r.status = RecommendationStatus::Insufficient;
        r.reason = "the busiest stream has " + std::to_string(top.sustainedPresents) + " recent presents; at least " +
                   std::to_string(options_.minSustainedPresents) + " are needed to recommend a stream";
        return r;
    }
    const double topCount = static_cast<double>(top.sustainedPresents);
    for (const auto& s : all) {
        // "within 20%": at most ambiguityFraction below the busiest stream (epsilon guards the exact boundary)
        const bool close = topCount - static_cast<double>(s.sustainedPresents) <= options_.ambiguityFraction * topCount + 1e-9;
        if (s.sustainedPresents >= options_.minSustainedPresents && close) r.candidates.push_back(s.key);
    }
    if (r.candidates.size() > 1) {
        r.status = RecommendationStatus::Ambiguous;
        r.reason = "the two busiest streams are within " + std::to_string(static_cast<int>(options_.ambiguityFraction * 100.0 + 0.5)) +
                   "% of each other; choose the stream to analyze";
        return r;
    }
    r.status = RecommendationStatus::Recommended;
    r.streamKey = top.key;
    r.candidates.clear();
    r.reason = "the busiest stream by sustained presents";
    return r;
}

StreamRecommendation StreamRegistry::recommend() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recommendLocked();
}

Status StreamRegistry::select(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (entries_.find(key) == entries_.end())
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "That presentation stream has not been seen in this capture.", key);
    selected_ = key;
    return Ok();
}

void StreamRegistry::clearSelection() {
    std::lock_guard<std::mutex> lock(mutex_);
    selected_.reset();
}

std::optional<std::string> StreamRegistry::selected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return selected_;
}

std::optional<std::string> StreamRegistry::effectiveStream() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (selected_) return selected_;
    const auto r = recommendLocked();
    if (r.status == RecommendationStatus::Recommended) return r.streamKey;
    return std::nullopt;
}

nlohmann::json StreamRegistry::toJson() const {
    std::lock_guard<std::mutex> lock(mutex_);
    nlohmann::json j;
    j["streams"] = streamsLocked();
    j["recommendation"] = recommendLocked();
    j["selected"] = selected_ ? nlohmann::json(*selected_) : nlohmann::json(nullptr);
    j["window_seconds"] = options_.windowSeconds;
    return j;
}

}  // namespace ludoris::capture::presentmon
