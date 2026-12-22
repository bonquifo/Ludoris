#pragma once
// B3.4: the set of presentation streams (process, swap chain) seen in a PresentMon capture. The render stream is
// chosen by SUSTAINED presents (presents in the most recent window of the capture). If the two busiest streams are
// within 20% of each other the choice is ambiguous and the caller must select one. Streams are never summed.
#include "../../domain/result.h"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::capture::presentmon {

struct StreamRegistryOptions {
    int windowSeconds = 10;                    // "sustained" = presents within the newest windowSeconds of capture time
    std::uint64_t minSustainedPresents = 30;   // a stream below this is never recommended
    double ambiguityFraction = 0.20;           // second within this fraction of the top -> ambiguous
};

struct StreamInfo {
    std::string key;           // "<pid>:<swapchain>"
    std::uint32_t pid = 0;
    std::string swapChain;
    std::string runtime;       // empty when the CSV has no runtime column
    std::uint64_t totalPresents = 0;
    std::uint64_t sustainedPresents = 0;
    std::uint64_t droppedPresents = 0;
    std::int64_t firstQpc = 0;
    std::int64_t lastQpc = 0;
};
void to_json(nlohmann::json& j, const StreamInfo& s);

enum class RecommendationStatus { NoStreams, Insufficient, Recommended, Ambiguous };
std::string_view toString(RecommendationStatus s);

struct StreamRecommendation {
    RecommendationStatus status = RecommendationStatus::NoStreams;
    std::optional<std::string> streamKey;      // set only when Recommended
    std::vector<std::string> candidates;       // Ambiguous: every stream within the fraction of the top
    std::string reason;
};
void to_json(nlohmann::json& j, const StreamRecommendation& r);

class StreamRegistry {
public:
    explicit StreamRegistry(std::int64_t qpcFrequency, StreamRegistryOptions options = {})
        : frequency_(qpcFrequency > 0 ? qpcFrequency : 1), options_(options) {}

    static std::string makeKey(std::uint32_t pid, const std::string& swapChain);

    // One call per distinct present (not per display-instance row).
    void observePresent(std::uint32_t pid, const std::string& swapChain, const std::string& runtime, std::int64_t qpc, bool dropped);

    std::vector<StreamInfo> streams() const;   // busiest first (sustained, then total, then key)
    StreamRecommendation recommend() const;
    // Manual choice (the CLI's --stream). NotFound when the stream has not been seen.
    Status select(const std::string& key);
    void clearSelection();
    std::optional<std::string> selected() const;
    // The manual selection if any, else the recommended stream when it is unambiguous.
    std::optional<std::string> effectiveStream() const;
    nlohmann::json toJson() const;

private:
    struct Entry {
        StreamInfo info;
        std::map<std::int64_t, std::uint32_t> perSecond;   // capture second -> presents
    };
    std::vector<StreamInfo> streamsLocked() const;
    StreamRecommendation recommendLocked() const;

    mutable std::mutex mutex_;
    std::int64_t frequency_;
    StreamRegistryOptions options_;
    std::map<std::string, Entry> entries_;
    std::int64_t newestSecond_ = 0;
    bool haveNewest_ = false;
    std::optional<std::string> selected_;
};

}  // namespace ludoris::capture::presentmon
