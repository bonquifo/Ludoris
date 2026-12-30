#include "patterns.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ludoris::analysis::game {
namespace {

std::string whole(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.0f", v);
    return text;
}

std::string at(const FieldMap& fields, const char* name) {
    const auto found = fields.find(name);
    return found == fields.end() ? std::string() : found->second;
}

double perHour(const RecordingFacts& r) {
    return r.activeSeconds > 0 ? static_cast<double>(r.stutters) / (r.activeSeconds / 3600.0) : 0.0;
}

}  // namespace

std::optional<Spacing> regularSpacing(const std::vector<double>& times) {
    if (times.size() < 5) return std::nullopt;
    std::vector<double> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    std::vector<double> gaps;
    for (std::size_t i = 1; i < sorted.size(); ++i) gaps.push_back(sorted[i] - sorted[i - 1]);
    std::vector<double> ordered = gaps;
    std::sort(ordered.begin(), ordered.end());
    const double median = ordered[ordered.size() / 2];
    if (median < 10.0) return std::nullopt;
    const auto close = std::count_if(gaps.begin(), gaps.end(), [&](double g) { return std::fabs(g - median) <= 0.1 * median; });
    const double share = static_cast<double>(close) / static_cast<double>(gaps.size());
    if (share < 0.7) return std::nullopt;
    return Spacing{median, share};
}

std::optional<double> stuttersAtMemoryDrops(const std::vector<double>& times, const std::vector<std::pair<double, double>>& memory) {
    if (times.size() < 5 || memory.size() < 3) return std::nullopt;
    std::vector<double> drops;
    for (std::size_t i = 1; i < memory.size(); ++i)
        if (memory[i].second <= 0.95 * memory[i - 1].second) drops.push_back(memory[i].first);
    if (drops.empty()) return 0.0;
    const auto near = std::count_if(times.begin(), times.end(), [&](double t) {
        return std::any_of(drops.begin(), drops.end(), [&](double d) { return std::fabs(d - t) <= 2.0; });
    });
    return static_cast<double>(near) / static_cast<double>(times.size());
}

std::vector<std::string> stutterPatterns(const std::vector<const RecordingFacts*>& setup, const std::vector<const RecordingFacts*>& all,
                                         const GameContext& context) {
    std::vector<std::string> out;

    // Evenly spaced stutters, in most recordings that have enough of them to tell.
    int judged = 0, regular = 0, collected = 0, coinciding = 0;
    double period = 0;
    for (const auto* r : setup) {
        if (r->stutterSeconds.size() < 5) continue;
        ++judged;
        if (const auto spacing = regularSpacing(r->stutterSeconds)) {
            ++regular;
            period += spacing->periodSeconds;
        }
        if (const auto share = stuttersAtMemoryDrops(r->stutterSeconds, r->privateBytes)) {
            ++collected;
            coinciding += *share >= 0.5 ? 1 : 0;
        }
    }
    if (regular > 0 && regular * 2 >= judged) {
        period /= regular;
        // Unreal collects its garbage about once a minute by default (gc.TimeBetweenPurgingPendingKillObjects, 61.1 s).
        if (context.engine == "unreal" && period >= 55 && period <= 67)
            out.push_back("Stutters come about every " + whole(period) + " seconds, which matches Unreal's usual memory clean-up "
                          "(garbage collection) (possible).");
        else
            out.push_back("Stutters come at a regular spacing of about " + whole(period) + " seconds, so something runs on a timer (possible).");
    }
    if (context.engine == "unity" && coinciding > 0 && coinciding * 2 >= collected)
        out.push_back("Stutters line up with the game freeing memory, which points to Unity's garbage collection (possible).");

    // Shader warm-up: on the same build and driver, the first recording against the later ones.
    std::vector<const RecordingFacts*> oldestFirst(all.rbegin(), all.rend());
    for (std::size_t i = 0; i < oldestFirst.size(); ++i) {
        const auto& first = *oldestFirst[i];
        const std::string build = at(first.fields, field::kBuild), driver = at(first.fields, field::kGpuDriver);
        const bool firstOfItsKind = std::none_of(oldestFirst.begin(), oldestFirst.begin() + static_cast<std::ptrdiff_t>(i),
                                                 [&](const RecordingFacts* r) {
                                                     return at(r->fields, field::kBuild) == build && at(r->fields, field::kGpuDriver) == driver;
                                                 });
        if (!firstOfItsKind || driver.empty() || !first.shaderCacheGrowth) continue;
        double later = 0, growth = 0;
        int count = 0;
        for (std::size_t j = i + 1; j < oldestFirst.size(); ++j) {
            const auto& r = *oldestFirst[j];
            if (at(r.fields, field::kBuild) != build || at(r.fields, field::kGpuDriver) != driver || !r.shaderCacheGrowth) continue;
            later += perHour(r);
            growth += *r.shaderCacheGrowth;
            ++count;
        }
        if (count == 0) continue;
        later /= count;
        growth /= count;
        const bool fell = perHour(first) >= 6.0 && perHour(first) >= 2.0 * later;
        const bool grewOnceFirst = *first.shaderCacheGrowth > 1024.0 * 1024.0 && *first.shaderCacheGrowth >= 3.0 * std::max(growth, 1.0);
        if (!fell || !grewOnceFirst) continue;
        std::string text = "Shaders were compiled during the first play and then cached: stutters fell from " + whole(perHour(first)) +
                           " to " + whole(later) + " an hour (likely).";
        if (context.pipelineCache) text += " The game ships a pipeline cache, so what was left was not in it.";
        if (i > 0) text += " The first play after a game or driver update is expected to be like this.";
        out.push_back(text);
        break;
    }
    return out;
}

}  // namespace ludoris::analysis::game
