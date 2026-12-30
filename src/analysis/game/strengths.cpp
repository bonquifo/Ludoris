#include "strengths.h"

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

std::string counted(std::size_t n) { return n == 1 ? std::string("1 recording") : std::to_string(n) + " recordings"; }

bool recurring(const std::vector<RuleRow>& rules, std::initializer_list<const char*> ids) {
    return std::any_of(rules.begin(), rules.end(), [&](const RuleRow& r) {
        return r.status == RuleStatus::Recurring &&
               std::any_of(ids.begin(), ids.end(), [&](const char* id) { return r.ruleId == id; });
    });
}

const RuleSeen* seen(const RecordingFacts& r, const std::string& rule) {
    for (const auto& s : r.rules)
        if (s.ruleId == rule) return &s;
    return nullptr;
}

std::vector<std::string> ids(const std::vector<const RecordingFacts*>& recordings) {
    std::vector<std::string> out;
    for (const auto* r : recordings) out.push_back(r->sessionId);
    return out;
}

// The recordings for which `value` is known, with the worst of the values (the largest when `largestIsWorst`).
struct Worst {
    std::vector<const RecordingFacts*> from;
    double value = 0;
};
template <class Get>
Worst worstOf(const std::vector<const RecordingFacts*>& recordings, Get get, bool largestIsWorst) {
    Worst out;
    for (const auto* r : recordings) {
        const std::optional<double> v = get(*r);
        if (!v) continue;
        if (out.from.empty() || (largestIsWorst ? *v > out.value : *v < out.value)) out.value = *v;
        out.from.push_back(r);
    }
    return out;
}

}  // namespace

Strengths strengthsOf(const std::vector<const RecordingFacts*>& recordings, const Numbers& numbers, const std::vector<RuleRow>& rules,
                      const GameRulesConfig& config) {
    Strengths out;
    if (static_cast<int>(recordings.size()) < config.strengthMinRecordings && numbers.seconds < config.strengthMinSeconds) {
        out.note = "Too little recorded to name strengths yet.";
        return out;
    }
    const auto add = [&](const char* id, const std::string& text, const std::vector<const RecordingFacts*>& from,
                         std::vector<std::string> ruleIds, std::vector<std::string> metrics) {
        out.items.push_back({id, text, ids(from), std::move(ruleIds), std::move(metrics)});
    };

    if (numbers.avgFps && numbers.onePercentLowFps && *numbers.avgFps > 0 &&
        *numbers.onePercentLowFps >= config.evenPacingShare * *numbers.avgFps && !recurring(rules, {"D14"}))
        add("even_pacing", "Even pacing: the slowest 1 % of frames still run at " + whole(*numbers.onePercentLowFps) + " a second, " +
                               whole(100.0 * *numbers.onePercentLowFps / *numbers.avgFps) + " % of the average, over " +
                               counted(recordings.size()) + ".",
            recordings, {}, {"1 % low", "average frames a second"});

    if (numbers.stuttersPerHour && numbers.seconds >= config.longRecordingSeconds &&
        *numbers.stuttersPerHour / 6.0 < config.rareStutterPer10Minutes && !recurring(rules, {"D04", "D06", "D07", "D08"}))
        add("rare_stutters", "Stutters are rare: " + whole(*numbers.stuttersPerHour) + " an hour, over " + counted(recordings.size()) + ".",
            recordings, {}, {"stutters per hour"});

    const auto shown = worstOf(recordings, [](const RecordingFacts& r) { return r.measured.shownShare; }, false);
    if (!shown.from.empty() && shown.value >= config.shownShare && !recurring(rules, {"D13"}))
        add("all_frames_shown", "Every frame reaches the screen: at least " + whole(100.0 * std::min(shown.value, 1.0)) +
                                    " % of the frames drawn were shown in each of " + counted(shown.from.size()) + ".",
            shown.from, {}, {"frames shown", "frames drawn"});

    // Processor headroom needs the thread figures; without them nothing is claimed.
    std::vector<const RecordingFacts*> threaded;
    double busiest = 0, cores = 0;
    bool roomy = true;
    for (const auto* r : recordings) {
        const auto& s = r->measured;
        if (!s.busiestThreadP95 || !s.gameCoresP95 || !s.logicalProcessors || *s.logicalProcessors <= 0) continue;
        threaded.push_back(r);
        busiest = std::max(busiest, *s.busiestThreadP95);
        cores = std::max(cores, *s.gameCoresP95);
        roomy = roomy && *s.busiestThreadP95 < config.busiestThreadCores && *s.gameCoresP95 < config.gameLogicalShare * *s.logicalProcessors;
    }
    if (!threaded.empty() && roomy && !recurring(rules, {"D02", "D03"}))
        add("cpu_headroom", "Processor headroom: the busiest thread stayed under " + whole(std::ceil(busiest * 100.0)) +
                                " % of a core for 95 % of the time and the game kept about " + whole(std::max(1.0, std::ceil(cores))) +
                                " logical processors busy, in " + counted(threaded.size()) + ".",
            threaded, {}, {"busiest thread", "cores kept busy"});

    const auto vram = worstOf(recordings, [](const RecordingFacts& r) { return r.measured.vramPeakShare; }, true);
    if (!vram.from.empty() && vram.value <= config.vramPeakShare && !recurring(rules, {"D05"}))
        add("vram_headroom", "Video memory to spare: the most used was " + whole(100.0 * vram.value) + " % of the card's memory, over " +
                                 counted(vram.from.size()) + ".",
            vram.from, {}, {"video memory used"});

    const auto ram = worstOf(recordings, [](const RecordingFacts& r) { return r.measured.ramAvailableMinShare; }, false);
    if (!ram.from.empty() && ram.value >= config.ramAvailableShare && !recurring(rules, {"D04", "D09"}))
        add("ram_headroom", "System memory to spare: at least " + whole(100.0 * ram.value) + " % stayed free, over " +
                                counted(ram.from.size()) + ".",
            ram.from, {}, {"memory still free"});

    // Rules that must never have triggered; `needed` picks the recordings that can speak for them.
    const auto neverTriggered = [&](const char* rule, bool longOnly, bool everyRecording) {
        std::vector<const RecordingFacts*> from;
        std::size_t eligible = 0;
        for (const auto* r : recordings) {
            if (longOnly && r->activeSeconds < config.longRecordingSeconds) continue;
            ++eligible;
            const RuleSeen* s = seen(*r, rule);
            if (s && s->state == "triggered") return std::vector<const RecordingFacts*>{};
            if (s && s->state == "not_triggered") from.push_back(r);
        }
        if (everyRecording && from.size() != eligible) from.clear();
        return from;
    };

    if (const auto from = neverTriggered("D09", true, false); !from.empty())
        add("steady_memory", "Memory use stays steady: it did not keep growing in any of " + counted(from.size()) + " of 30 minutes or more.",
            from, {"D09"}, {"private memory"});
    if (const auto from = neverTriggered("D06", false, true); !from.empty())
        add("no_storage_stalls", "No stalls from the drive in any of " + counted(from.size()) + ".", from, {"D06"}, {"disk reads"});

    std::vector<const RecordingFacts*> cool;
    bool heated = false;
    for (const auto* r : recordings) {
        const RuleSeen* d10 = seen(*r, "D10");
        heated = heated || (r->measured.heatOrHardwareSlowdown && *r->measured.heatOrHardwareSlowdown) || (d10 && d10->state == "triggered");
        if (r->measured.heatOrHardwareSlowdown) cool.push_back(r);
    }
    if (!cool.empty() && !heated)
        add("no_thermal", "No slowdown from heat or the card's power circuits in any of " + counted(cool.size()) + ".", cool, {"D10"},
            {"clock event reasons"});

    if (const auto from = neverTriggered("D14", true, false); !from.empty())
        add("no_decay", "The frame rate holds over long play: no fall in any of " + counted(from.size()) + " of 30 minutes or more.", from,
            {"D14"}, {"frames a second over time"});
    return out;
}

}  // namespace ludoris::analysis::game
