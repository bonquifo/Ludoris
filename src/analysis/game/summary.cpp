#include "summary.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace ludoris::analysis::game {
namespace {

std::string whole(double v) { return std::to_string(static_cast<long long>(std::llround(v))); }

// "78 %", "<1 %" for a share that is there but rounds to nothing.
std::string percent(double share) {
    if (share > 0 && share < 0.005) return "<1 %";
    return whole(share * 100.0) + " %";
}

std::string oneDecimal(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", v);
    return text;
}

double weightedMedian(std::vector<std::pair<double, double>> values) {
    std::sort(values.begin(), values.end());
    double total = 0;
    for (const auto& [v, w] : values) total += w;
    double seen = 0;
    for (const auto& [v, w] : values) {
        seen += w;
        if (seen * 2.0 >= total) return v;
    }
    return values.back().first;
}

std::optional<double> medianOf(const std::vector<std::pair<double, double>>& values) {
    return values.empty() ? std::nullopt : std::optional<double>(weightedMedian(values));
}

// Rendered frame times of every recording, added together.
struct Histogram {
    std::vector<std::int64_t> bins;
    std::int64_t overflow = 0, count = 0;
    double overflowMs = 0;

    void add(const PerformanceModel& m) {
        if (bins.size() < m.histogram.size()) bins.resize(m.histogram.size(), 0);
        for (std::size_t i = 0; i < m.histogram.size(); ++i) {
            bins[i] += m.histogram[i];
            count += m.histogram[i];
        }
        overflow += m.overflowCount;
        count += m.overflowCount;
        overflowMs += m.overflowMs;
    }
    // Nearest rank, read as the middle of its 0.25 ms bin; frames of 100 ms or longer count as their mean.
    std::optional<double> at(double p) const {
        if (count == 0) return std::nullopt;
        const auto wanted = static_cast<std::int64_t>(std::ceil(p * static_cast<double>(count)));
        std::int64_t seen = 0;
        for (std::size_t i = 0; i < bins.size(); ++i) {
            seen += bins[i];
            if (seen >= wanted) return (static_cast<double>(i) + 0.5) * 0.25;
        }
        return overflow > 0 ? std::optional<double>(overflowMs / static_cast<double>(overflow)) : std::nullopt;
    }
};

// Every stretch of the recordings that have a model.
struct Pool {
    std::vector<const Stretch*> stretches;
    Histogram histogram;
    std::int64_t frames = 0, presents = 0, slowFrames = 0, slowGpu = 0, slowCpu = 0;
    double seconds = 0;
    int recordings = 0;
};

Pool poolOf(const std::vector<const RecordingFacts*>& recordings) {
    Pool p;
    for (const auto* r : recordings) {
        if (!r->model || r->model->empty()) continue;
        ++p.recordings;
        for (const auto& s : r->model->stretches) p.stretches.push_back(&s);
        p.histogram.add(*r->model);
        p.frames += r->model->frames;
        p.presents += r->model->presents;
        p.seconds += r->model->seconds;
        p.slowFrames += r->model->slowFrames;
        p.slowGpu += r->model->slowGpu;
        p.slowCpu += r->model->slowCpu;
    }
    return p;
}

Shares sharesOf(const std::vector<const Stretch*>& stretches) {
    Shares s;
    for (const auto* st : stretches) {
        s.seconds += st->seconds;
        switch (st->limit) {
            case Limit::Gpu: s.gpu += st->seconds; break;
            case Limit::Cpu: s.cpu += st->seconds; break;
            case Limit::Cap: s.cap += st->seconds; break;
            case Limit::None: s.none += st->seconds; break;
        }
    }
    if (s.seconds > 0) {
        s.gpu /= s.seconds;
        s.cpu /= s.seconds;
        s.cap /= s.seconds;
        s.none /= s.seconds;
    }
    return s;
}

std::string labelOf(const Shares& s, const SummaryConfig& c) {
    if (s.seconds <= 0) return "unknown";
    if (s.cap >= c.labelMostly) return "capped";
    if (s.gpu >= c.labelMostly && s.cpu < c.labelOther) return "mostly_gpu";
    if (s.cpu >= c.labelMostly && s.gpu < c.labelOther) return "mostly_cpu";
    if (s.gpu >= c.labelOther && s.cpu >= c.labelOther) return "mixed";
    return "none";
}

std::string labelWords(const std::string& label) {
    if (label == "mostly_gpu") return "MOSTLY GPU-BOUND";
    if (label == "mostly_cpu") return "MOSTLY CPU-BOUND";
    if (label == "mixed") return "MIXED";
    if (label == "capped") return "FRAME-CAPPED";
    return "NO CLEAR LIMIT";
}

// The rate of the stream a cap holds: frames presented when generated ones make it, otherwise frames rendered.
double rateOf(const Stretch& s, bool shown) {
    const double ms = shown ? s.presentMs : s.frameMs;
    return ms > 0 ? 1000.0 / ms : 0;
}

bool closerToShown(const Pool& pool, double goal) {
    std::vector<std::pair<double, double>> shown, rendered;
    for (const auto* s : pool.stretches) {
        shown.emplace_back(rateOf(*s, true), s->seconds);
        rendered.emplace_back(rateOf(*s, false), s->seconds);
    }
    if (shown.empty()) return false;
    return std::fabs(weightedMedian(shown) - goal) < std::fabs(weightedMedian(rendered) - goal);
}

double heldShare(const Pool& pool, const Goal& goal, const SummaryConfig& c) {
    double held = 0, total = 0;
    for (const auto* s : pool.stretches) {
        total += s->seconds;
        if (rateOf(*s, goal.againstShown) >= c.goalReached * *goal.fps) held += s->seconds;
    }
    return total > 0 ? held / total : 0;
}

// GAME_SUMMARY_PLAN §2.1: the first source that applies.
Goal goalOf(const std::vector<const RecordingFacts*>& recordings, const Pool& pool, bool generation, const SummaryConfig& c) {
    Goal goal;
    goal.source = "none";
    if (pool.stretches.empty()) return goal;

    double capped = 0, total = 0;
    std::vector<std::pair<double, double>> rates;
    for (const auto* s : pool.stretches) {
        total += s->seconds;
        if (s->limit != Limit::Cap) continue;
        capped += s->seconds;
        if (s->capRate) rates.emplace_back(*s->capRate, s->seconds);
    }
    if (total > 0 && capped / total >= c.capSeenShare && !rates.empty()) {
        goal.fps = weightedMedian(rates);
        goal.source = "measured_cap";
        goal.againstShown = generation && closerToShown(pool, *goal.fps);
        return goal;
    }

    for (const auto* r : recordings)
        if (r->capFps) {
            goal.fps = *r->capFps;
            goal.source = r->capSource;
            break;
        }
    if (!goal.fps)
        for (const auto* r : recordings)
            if (r->vsyncOn.value_or(false) && r->refreshHz && *r->refreshHz > 0) {
                goal.fps = *r->refreshHz;
                goal.source = "vsync";
                break;
            }
    if (!goal.fps) return goal;
    goal.againstShown = generation && closerToShown(pool, *goal.fps);
    // A cap the game almost never reaches is above what this PC does here: the game is treated as uncapped.
    if (heldShare(pool, goal, c) < c.goalReachable) {
        goal.note = "The cap of " + whole(*goal.fps) + " is above what this PC reaches in this game.";
        goal.fps.reset();
        goal.source = "none";
    }
    return goal;
}

std::string sourceWords(const std::string& source) {
    if (source == "measured_cap") return "a cap seen in the frames";
    if (source == "game_settings") return "the game\xE2\x80\x99s frame cap";
    if (source == "driver_profile") return "the NVIDIA profile\xE2\x80\x99s cap";
    if (source == "vsync") return "VSync at the screen\xE2\x80\x99s refresh rate";
    return "the cap you entered";
}

std::string gradeOf(double medianMs, double worstMs, double hitches, const SummaryConfig& c) {
    const double spread = worstMs - medianMs;
    const double low = worstMs > 0 ? medianMs / worstMs : 0;       // 1 % low as a share of the median rate
    if ((spread > c.roughSpreadMs && low < c.roughLowShare) || hitches >= c.roughHitches) return "rough";
    if ((spread <= c.smoothSpreadMs || low >= c.smoothLowShare) && hitches < c.smoothHitches) return "smooth";
    return "some_hitches";
}

std::string gradeWords(const std::string& grade) {
    return grade == "smooth" ? "SMOOTH" : grade == "rough" ? "ROUGH" : "SOME HITCHES";
}

Ceilings ceilingsOf(const Pool& pool) {
    std::vector<std::pair<double, double>> delivered, gpu, low, high, clocks, loaded;
    for (const auto* s : pool.stretches) {
        if (s->frameMs > 0) delivered.emplace_back(1000.0 / s->frameMs, s->seconds);
        if (s->gpuMs && *s->gpuMs > 0) gpu.emplace_back(1000.0 / *s->gpuMs, s->seconds);
        if (s->cpuMs && *s->cpuMs > 0) low.emplace_back(1000.0 / *s->cpuMs, s->seconds);
        if (s->threadCores && s->frameMs > 0) high.emplace_back(1000.0 / s->frameMs / std::max(*s->threadCores, 0.05), s->seconds);
        if (s->gpuClockMhz) {
            clocks.emplace_back(*s->gpuClockMhz, s->seconds);
            if (s->gpuUtil.value_or(0) >= 90.0) loaded.emplace_back(*s->gpuClockMhz, s->seconds);
        }
    }
    Ceilings out;
    out.delivered = medianOf(delivered);
    out.gpu = medianOf(gpu);
    out.cpuLow = medianOf(low);
    out.cpuHigh = medianOf(high);
    // One-second thread figures can put the upper bound below what was delivered, which is not possible.
    if (out.cpuHigh && out.delivered) out.cpuHigh = std::max(*out.cpuHigh, std::max(*out.delivered, out.cpuLow.value_or(0)));
    if (out.cpuHigh && out.delivered) {
        const double ceiling = out.gpu ? std::min(*out.gpu, *out.cpuHigh) : *out.cpuHigh;
        if (ceiling > 0) out.efficiency = *out.delivered / ceiling;
    }
    if (out.gpu && !clocks.empty()) {
        if (loaded.empty()) out.gpuAtLeast = true;
        else {
            std::sort(loaded.begin(), loaded.end());
            const double highest = loaded[static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(loaded.size()))) - 1].first;
            out.gpuAtLeast = weightedMedian(clocks) < 0.95 * highest;
        }
    }
    return out;
}

int priority(PartState::Kind kind) {
    switch (kind) {
        case PartState::Kind::Bottleneck: return 5;
        case PartState::Kind::WeakLink: return 4;
        case PartState::Kind::Below: return 3;
        case PartState::Kind::Watch: return 2;
        case PartState::Kind::Pace: return 1;
    }
    return 0;
}

// One state for each part: the weightiest, with what the others said added to its words.
void addPart(std::vector<PartState>& parts, const std::string& part, PartState::Kind kind, const std::string& text,
             const std::string& brief = {}) {
    for (auto& p : parts) {
        if (p.part != part) continue;
        if (priority(kind) > priority(p.kind)) {
            const std::string old = p.text;
            const bool wasPace = p.kind == PartState::Kind::Pace;
            p.kind = kind;
            p.text = text;
            p.brief = brief;
            if (old != text && !wasPace) p.text += " \xC2\xB7 " + old;
        } else if (p.text.find(text) == std::string::npos && kind != PartState::Kind::Pace) {
            p.text += " \xC2\xB7 " + text;
        }
        return;
    }
    parts.push_back({part, kind, text, brief});
}

// A rule's share of all play (seconds of supporting stretches over all recorded seconds).
double playShare(const std::vector<const RecordingFacts*>& recordings, const std::string& rule) {
    double seen = 0, total = 0;
    for (const auto* r : recordings) {
        total += r->activeSeconds;
        for (const auto& s : r->rules)
            if (s.ruleId == rule && s.state == "triggered") seen += s.share * r->activeSeconds;
    }
    return total > 0 ? seen / total : 0;
}

struct Finding {
    std::string rule, confidence, words;
};

std::string findingWords(const std::string& rule) {
    static const std::map<std::string, std::string> words = {
        {"D03", "One of the game\xE2\x80\x99s threads fills a processor core in slow moments"},
        {"D04", "System memory runs short"},
        {"D05", "Video memory is close to full"},
        {"D06", "Pauses while the game reads from the drive"},
        {"D07", "Pauses while the game waits on itself"},
        {"D08", "Hitches from shaders being built"},
        {"D09", "The game\xE2\x80\x99s memory use keeps growing"},
        {"D10", "The graphics card slows down under heat or power limits"},
        {"D12", "Other programs compete for the processor or graphics card"},
        {"D13", "The screen shows fewer frames than the game draws"},
        {"D14", "The frame rate falls over a long session"},
        {"D15", "Other programs\xE2\x80\x99 code runs inside the game"}};
    const auto found = words.find(rule);
    return found == words.end() ? std::string() : found->second;
}

// "possible, in 2 of 12 recordings". A recording that could not check for it is not counted as one without it.
std::string seenWords(const RuleRow& r) {
    if (r.total <= 1) return r.confidence;
    if (r.evaluated >= r.total) return r.confidence + ", in " + std::to_string(r.triggered) + " of " + std::to_string(r.total) + " recordings";
    if (r.evaluated == 1) return r.confidence + ", in the 1 recording that could be checked";
    return r.confidence + ", in " + std::to_string(r.triggered) + " of the " + std::to_string(r.evaluated) + " recordings that could be checked";
}

// §4.4: findings seen in enough of play, not inconclusive, that affect the rate or hitches. Never "GPU-bound".
std::vector<Finding> findingsOf(const std::vector<const RecordingFacts*>& recordings, const std::vector<RuleRow>& rules,
                                const SummaryConfig& c) {
    std::vector<Finding> out;
    for (const auto& r : rules) {
        const std::string words = findingWords(r.ruleId);
        if (words.empty() || r.triggered == 0 || r.confidence == "inconclusive" || r.confidence == "unavailable") continue;
        if (playShare(recordings, r.ruleId) < c.findingShare) continue;
        out.push_back({r.ruleId, r.confidence, words + " (" + seenWords(r) + ")"});
    }
    return out;
}

bool has(const std::vector<Finding>& findings, const char* rule) {
    return std::any_of(findings.begin(), findings.end(), [&](const Finding& f) { return f.rule == rule; });
}

const char* partName(const std::string& part) {
    if (part == "gpu") return "The graphics card";
    if (part == "cpu") return "The processor side";
    if (part == "memory") return "System memory";
    if (part == "disk") return "The drive";
    return "The screen";
}

struct Telemetries {
    std::optional<double> gpuTempAvg, gpuTempMax, gpuPowerAvg, gpuPowerMax, gpuPowerLimit, heldPower, heldHeat;
    std::optional<double> cpuPowerAvg, cpuPowerMax, cpuRatedPower, thread, vramShare, memoryLow, memoryHigh, ramFreeShare;
};

// Averages are weighted by the length of each recording; highest and lowest values are over all of them.
Telemetries pooled(const std::vector<const RecordingFacts*>& recordings) {
    Telemetries t;
    const auto average = [&](std::optional<double> Telemetry::* field) {
        double sum = 0, weight = 0;
        for (const auto* r : recordings)
            if (const auto& v = r->telemetry.*field) {
                sum += *v * r->activeSeconds;
                weight += r->activeSeconds;
            }
        return weight > 0 ? std::optional<double>(sum / weight) : std::nullopt;
    };
    const auto extreme = [&](std::optional<double> Telemetry::* field, bool highest) {
        std::optional<double> out;
        for (const auto* r : recordings)
            if (const auto& v = r->telemetry.*field)
                if (!out || (highest ? *v > *out : *v < *out)) out = *v;
        return out;
    };
    t.gpuTempAvg = average(&Telemetry::gpuTempAvg);
    t.gpuTempMax = extreme(&Telemetry::gpuTempMax, true);
    t.gpuPowerAvg = average(&Telemetry::gpuPowerAvg);
    t.gpuPowerMax = extreme(&Telemetry::gpuPowerMax, true);
    t.gpuPowerLimit = extreme(&Telemetry::gpuPowerLimit, true);
    t.heldPower = average(&Telemetry::heldPowerShare);
    t.heldHeat = average(&Telemetry::heldHeatShare);
    t.cpuPowerAvg = average(&Telemetry::cpuPowerAvg);
    t.cpuPowerMax = extreme(&Telemetry::cpuPowerMax, true);
    t.cpuRatedPower = extreme(&Telemetry::cpuRatedPowerW, true);
    t.thread = average(&Telemetry::busiestThreadMedian);
    t.memoryLow = extreme(&Telemetry::gameMemoryLowBytes, false);
    t.memoryHigh = extreme(&Telemetry::gameMemoryHighBytes, true);
    for (const auto* r : recordings) {
        const auto& v = r->telemetry;
        if (v.vramPeakBytes && v.vramTotalBytes && *v.vramTotalBytes > 0) {
            const double share = *v.vramPeakBytes / *v.vramTotalBytes;
            if (!t.vramShare || share > *t.vramShare) t.vramShare = share;
        }
        if (r->measured.ramAvailableMinShare && (!t.ramFreeShare || *r->measured.ramAvailableMinShare < *t.ramFreeShare))
            t.ramFreeShare = r->measured.ramAvailableMinShare;
    }
    return t;
}

// The newest recording's checks: a hardware setting describes the PC as it is now.
std::vector<HardwareCheck> checksOf(const std::vector<const RecordingFacts*>& recordings) {
    const RecordingFacts* newest = nullptr;
    for (const auto* r : recordings)
        if (!r->hardware.empty() && (!newest || r->startUtc > newest->startUtc)) newest = r;
    return newest ? newest->hardware : std::vector<HardwareCheck>{};
}

std::string lengthText(double seconds) {
    const auto minutes = static_cast<long long>(std::llround(seconds / 60.0));
    if (minutes < 60) return std::to_string(minutes) + " min";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

std::string gigabytes(double bytes) { return oneDecimal(bytes / 1073741824.0); }

// A ceiling this high comes from a part that had next to nothing to do; its exact figure means nothing.
constexpr double kBeyond = 1000;
std::string rate(double fps, const char* qualifier) {
    return fps >= kBeyond ? std::string("over 1000 FPS") : qualifier + whole(fps) + " FPS";
}

}  // namespace

std::string hitchRate(double perHour) {
    if (perHour < 0.5) return "Almost no hitches";
    const double seconds = 3600.0 / perHour;
    if (seconds >= 5400) return "About one hitch every " + whole(seconds / 3600.0) + " hours";
    if (seconds >= 90) return "About one hitch every " + whole(seconds / 60.0) + " minutes";
    if (seconds >= 45) return "About one hitch a minute";
    return "About one hitch every " + whole(std::max(1.0, seconds)) + " seconds";
}

std::string stallLine(double share, const std::optional<double>& longestMs) {
    if (share <= 0) return "Stall rate 0 %: the picture never stalled";
    char percentText[16];
    std::snprintf(percentText, sizeof percentText, "%.2f", share * 100);
    const double perHour = share * 3600.0;
    std::string out = "Stall rate " + (share < 0.0001 ? std::string("under 0.01") : std::string(percentText)) + " % of the time (" +
                      (perHour < 1.5 ? std::string("about a second or less") : "about " + whole(perHour) + " seconds") + " an hour)";
    if (longestMs) {
        if (*longestMs < 1000) out += "; longest stall " + whole(*longestMs) + " ms";
        else {
            char seconds[32];
            std::snprintf(seconds, sizeof seconds, "%.1f", *longestMs / 1000.0);
            out += std::string("; longest stall ") + seconds + " s";
        }
    }
    return out;
}

GameSummary summarise(const std::vector<const RecordingFacts*>& recordings, const Numbers& numbers, const std::vector<RuleRow>& rules,
                      const SummaryConfig& c) {
    GameSummary out;
    const Pool pool = poolOf(recordings);
    if (pool.stretches.empty() || pool.frames == 0 || pool.seconds <= 0) return out;
    out.available = true;

    out.frameGeneration = pool.presents > 0 && static_cast<double>(pool.presents - pool.frames) > 0.2 * static_cast<double>(pool.presents);
    out.renderedFps = static_cast<double>(pool.frames) / pool.seconds;
    if (out.frameGeneration) out.shownFps = numbers.shownFps ? numbers.shownFps : numbers.avgFps;
    const auto p50 = pool.histogram.at(0.5), p95 = pool.histogram.at(0.95), p99 = pool.histogram.at(0.99);
    if (p50 && *p50 > 0) out.medianFps = 1000.0 / *p50;
    if (p95 && *p95 > 0) out.steadyFps = 1000.0 / *p95;
    if (p99 && *p99 > 0 && pool.frames >= 100) out.onePercentLowFps = 1000.0 / *p99;
    out.hitchesPerHour = numbers.stuttersPerHour;
    out.stallShare = numbers.stallShare;
    out.longestStallMs = numbers.longestStallMs;
    if (p50 && p99) out.grade = gradeOf(*p50, *p99, numbers.stuttersPerHour.value_or(0), c);

    out.shares = sharesOf(pool.stretches);
    out.label = labelOf(out.shares, c);
    out.ceilings = ceilingsOf(pool);
    out.goal = goalOf(recordings, pool, out.frameGeneration, c);
    if (out.goal.fps) {
        out.goalHeldShare = heldShare(pool, out.goal, c);
        out.meetsGoal = *out.goalHeldShare >= c.goalMet;
    }

    const auto t = pooled(recordings);
    const auto findings = findingsOf(recordings, rules, c);
    out.hardware = checksOf(recordings);
    const bool struggling = (out.meetsGoal && !*out.meetsGoal) || (!out.grade.empty() && out.grade != "smooth");

    // ---- parts ----
    bool belowUnexplained = false, cappedBelow = false;
    const auto paceParts = [&](const Shares& s) {
        if (s.gpu >= c.bottleneckShare)
            addPart(out.parts, "gpu", PartState::Kind::Pace, "Sets the pace, no problem");
        if (s.cpu >= c.bottleneckShare)
            addPart(out.parts, "cpu", PartState::Kind::Pace, "Sets the pace, no problem");
    };
    if (out.meetsGoal && !*out.meetsGoal) {
        std::vector<const Stretch*> below;
        for (const auto* s : pool.stretches)
            if (rateOf(*s, out.goal.againstShown) < c.goalReached * *out.goal.fps) below.push_back(s);
        const Shares b = sharesOf(below);
        if (b.gpu >= c.bottleneckShare)
            addPart(out.parts, "gpu", PartState::Kind::Bottleneck, "Bottleneck: limits " + percent(b.gpu) + " of the time below your goal",
                    "Bottleneck: " + percent(b.gpu) + " below goal");
        if (b.cpu >= c.bottleneckShare)
            addPart(out.parts, "cpu", PartState::Kind::Bottleneck, "Bottleneck: limits " + percent(b.cpu) + " of the time below your goal",
                    "Bottleneck: " + percent(b.cpu) + " below goal");
        cappedBelow = b.cap >= 0.5;
        belowUnexplained = !cappedBelow && b.gpu < c.bottleneckShare && b.cpu < c.bottleneckShare;
    } else {
        paceParts(out.shares);
        if (!out.goal.fps && struggling && pool.slowFrames > 0 && !has(findings, "D04") && !has(findings, "D05") &&
            !has(findings, "D06") && !has(findings, "D08") && !has(findings, "D10")) {
            const double gpu = static_cast<double>(pool.slowGpu) / static_cast<double>(pool.slowFrames);
            const double cpu = static_cast<double>(pool.slowCpu) / static_cast<double>(pool.slowFrames);
            if (gpu >= 0.5) addPart(out.parts, "gpu", PartState::Kind::Bottleneck, "Bottleneck: behind the slowest frames");
            else if (cpu >= 0.5) addPart(out.parts, "cpu", PartState::Kind::Bottleneck, "Bottleneck: behind the slowest frames");
        }
    }
    const auto weak = [&](const char* part, const std::string& text) {
        addPart(out.parts, part, struggling ? PartState::Kind::WeakLink : PartState::Kind::Watch, text);
    };
    if (t.vramShare && *t.vramShare >= c.vramFull) weak("gpu", "Video memory " + percent(*t.vramShare) + " full");
    if (t.ramFreeShare && *t.ramFreeShare <= c.ramLow) weak("memory", "Only " + percent(*t.ramFreeShare) + " of system memory stayed free");
    if (t.heldHeat && *t.heldHeat >= c.heatShare) weak("gpu", "Slowed by heat " + percent(*t.heldHeat) + " of the time");
    if (has(findings, "D06")) weak("disk", "Drive stalls");
    for (const auto& check : out.hardware)
        if (check.state == HardwareCheck::State::Below) addPart(out.parts, check.part, PartState::Kind::Below, check.text, check.brief);

    // ---- words ----
    out.headline = labelWords(out.label) + " \xC2\xB7 " +
                   (out.meetsGoal ? std::string(*out.meetsGoal ? "MEETS" : "MISSES") + " YOUR GOAL OF " + whole(*out.goal.fps) + " FPS"
                                  : gradeWords(out.grade));
    out.splitLine = "Graphics card " + percent(out.shares.gpu) + "  \xC2\xB7  Processor " + percent(out.shares.cpu) +
                    (out.shares.cap > 0.005 ? "  \xC2\xB7  Frame cap " + percent(out.shares.cap) : "") + "  \xC2\xB7  No clear limit " +
                    percent(out.shares.none);

    if (out.label == "mostly_gpu") out.explanation.push_back("The graphics card usually sets the frame rate.");
    else if (out.label == "mostly_cpu") out.explanation.push_back("The processor side usually sets the frame rate.");
    else if (out.label == "mixed") out.explanation.push_back("The graphics card and the processor each set the pace in parts of play.");
    else if (out.label == "capped") out.explanation.push_back("A frame cap or VSync usually sets the pace.");
    else out.explanation.push_back("Neither the graphics card nor the processor is clearly the limit.");

    std::vector<std::string> red;
    for (const auto& p : out.parts)
        if (p.kind == PartState::Kind::Bottleneck || p.kind == PartState::Kind::WeakLink) red.push_back(partName(p.part));
    if (!red.empty()) {
        std::string names = red[0];
        for (std::size_t i = 1; i < red.size(); ++i) {
            std::string name = red[i];
            name[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
            names += (i + 1 == red.size() ? " and " : ", ") + name;
        }
        const bool onlySlowMoments = std::all_of(out.parts.begin(), out.parts.end(), [](const PartState& p) {
            return (p.kind != PartState::Kind::Bottleneck && p.kind != PartState::Kind::WeakLink) ||
                   p.text.find("slowest frames") != std::string::npos;
        });
        out.explanation.push_back(names + (red.size() == 1 ? " is" : " are") +
                                  (onlySlowMoments ? " behind the slowest moments." : " holding the game back."));
    } else if (out.meetsGoal && *out.meetsGoal) {
        out.explanation.push_back("Nothing is a bottleneck: the game reaches your goal.");
    } else if (!out.meetsGoal && out.grade == "smooth") {
        out.explanation.push_back("Nothing is a bottleneck: the game runs evenly.");
    } else if (cappedBelow) {
        out.explanation.push_back("The game is below your goal while a frame cap holds it: that is a setting, not a hardware limit.");
    } else if (belowUnexplained) {
        out.explanation.push_back("The game is below your goal, and the cause is not known.");
    }
    if (out.label == "mostly_gpu" && out.ceilings.gpu && out.ceilings.delivered && *out.ceilings.gpu > 0)
        out.explanation.push_back("The game runs at " + percent(std::min(1.0, *out.ceilings.delivered / *out.ceilings.gpu)) +
                                  " of what the graphics card can draw at these settings.");
    if (out.ceilings.efficiency && *out.ceilings.efficiency < c.efficiencyLow)
        out.explanation.push_back("Something besides the processor and graphics card costs frames (waits, storage or the driver).");
    if (has(findings, "D08") && out.grade != "smooth") out.explanation.push_back("Some hitches come from shaders being built.");
    if (!out.goal.note.empty()) out.explanation.push_back(out.goal.note);

    // How it runs.
    if (out.frameGeneration && out.shownFps)
        out.howItRuns.push_back("Average " + whole(*out.shownFps) + " FPS shown, about " + whole(*out.renderedFps) + " rendered");
    else out.howItRuns.push_back("Average " + whole(*out.renderedFps) + " FPS");
    if (out.onePercentLowFps) out.howItRuns.push_back("Slow moments (1% low) " + whole(*out.onePercentLowFps) + " FPS" +
                                                      (out.frameGeneration ? " rendered" : ""));
    if (out.hitchesPerHour) out.howItRuns.push_back(hitchRate(*out.hitchesPerHour));
    if (out.stallShare) out.howItRuns.push_back(stallLine(*out.stallShare, out.longestStallMs));
    if (out.goalHeldShare)
        out.howItRuns.push_back("Holds " + whole(*out.goal.fps) + " FPS " + percent(*out.goalHeldShare) + " of the time (" +
                                sourceWords(out.goal.source) + ")");
    if (out.steadyFps)
        out.howItRuns.push_back("Steady at " + whole(*out.steadyFps) + " FPS or more 95 % of the time" +
                                (out.frameGeneration ? " (rendered)" : ""));

    // What this PC can do here.
    if (out.ceilings.gpu)
        out.canDo.push_back(std::string("Graphics card: ") + rate(*out.ceilings.gpu, out.ceilings.gpuAtLeast ? "at least " : "about "));
    const bool cpuRange = out.ceilings.cpuLow && out.ceilings.cpuHigh && *out.ceilings.cpuHigh > *out.ceilings.cpuLow * 1.05 &&
                          *out.ceilings.cpuLow < kBeyond;
    if (cpuRange)
        out.canDo.push_back("Processor side: likely " + whole(*out.ceilings.cpuLow) + " to " + whole(*out.ceilings.cpuHigh) + " FPS");
    else if (out.ceilings.cpuLow && out.ceilings.cpuHigh)
        out.canDo.push_back("Processor side: " + rate(*out.ceilings.cpuLow, "about "));
    else if (out.ceilings.cpuLow)
        out.canDo.push_back("Processor side: " + rate(*out.ceilings.cpuLow, "at least ") + " (threads were not sampled)");

    // What it uses.
    if (t.vramShare) out.uses.push_back("Video memory at most " + percent(*t.vramShare) + " of the card");
    if (t.memoryLow && t.memoryHigh) {
        const auto low = gigabytes(*t.memoryLow), high = gigabytes(*t.memoryHigh);
        out.uses.push_back("Game memory " + (low == high ? low : low + " to " + high) + " GB");
    }
    if (t.thread) out.uses.push_back("Busiest thread usually " + percent(*t.thread) + " of one core");

    // Temperature and power.
    if (t.gpuTempAvg)
        out.temperature.push_back("Graphics card " + whole(*t.gpuTempAvg) + " \xC2\xB0""C" +
                                  (t.gpuTempMax ? " (" + whole(*t.gpuTempMax) + " \xC2\xB0""C highest)" : ""));
    if (t.gpuPowerAvg)
        out.temperature.push_back("Graphics card power " + whole(*t.gpuPowerAvg) + " W" +
                                  (t.gpuPowerLimit ? " of " + whole(*t.gpuPowerLimit) + " W" : "") +
                                  (t.heldPower && *t.heldPower >= 0.005 ? ", at the power limit " + percent(*t.heldPower) + " of the time" : ""));
    if (t.heldHeat)
        out.temperature.push_back(*t.heldHeat < 0.005 ? "Graphics card never slowed by heat"
                                                      : "Graphics card slowed by heat " + percent(*t.heldHeat) + " of the time");
    if (t.cpuPowerAvg)
        out.temperature.push_back("Processor power " + whole(*t.cpuPowerAvg) + " W" +
                                  (t.cpuPowerMax ? " (" + whole(*t.cpuPowerMax) + " W highest)" : "") +
                                  (t.cpuRatedPower ? ", rated " + whole(*t.cpuRatedPower) + " W (a processor may draw more by design)" : ""));
    out.temperature.push_back("Processor temperature: not measured on this PC");

    // Your hardware.
    for (const auto& check : out.hardware)
        out.yourHardware.push_back(check.text);

    // What holds it back.
    for (const auto& p : out.parts)
        if (p.kind != PartState::Kind::Pace && p.kind != PartState::Kind::Watch)
            // A rating check names its part itself.
            out.holdsBack.push_back(p.kind == PartState::Kind::Below ? p.text : std::string(partName(p.part)) + " \xC2\xB7 " + p.text);
    // A finding about a condition (a full thread or memory, heat) costs something only when the game does not run well;
    // pauses, shader hitches, lost frames and a falling rate are costs in themselves.
    for (const auto& f : findings) {
        const bool condition = f.rule == "D03" || f.rule == "D04" || f.rule == "D05" || f.rule == "D09" || f.rule == "D10" ||
                               f.rule == "D12" || f.rule == "D15";
        if (!condition || struggling) out.holdsBack.push_back(f.words);
    }

    // What works well: at most three.
    const auto good = [&](const std::string& text) {
        if (out.worksWell.size() < 3) out.worksWell.push_back(text);
    };
    if (out.meetsGoal && *out.meetsGoal) good("Holds your goal of " + whole(*out.goal.fps) + " FPS");
    if (out.grade == "smooth") good("Runs evenly, with few hitches");
    if (t.vramShare && *t.vramShare < 0.7) good("Plenty of video memory to spare");
    if (t.ramFreeShare && *t.ramFreeShare >= 0.3) good("Plenty of system memory to spare");
    if (t.heldHeat && *t.heldHeat < 0.005) good("The graphics card never slows from heat");

    // Worth trying: at most two, each tied to something found.
    const auto tryIt = [&](const std::string& text) {
        if (out.worthTrying.size() < 2 && std::find(out.worthTrying.begin(), out.worthTrying.end(), text) == out.worthTrying.end())
            out.worthTrying.push_back(text);
    };
    const auto isRed = [&](const char* part) {
        return std::any_of(out.parts.begin(), out.parts.end(), [&](const PartState& p) {
            return p.part == part && p.kind == PartState::Kind::Bottleneck;
        });
    };
    if (isRed("gpu")) tryIt("Lower the render resolution or upscaler quality first: the graphics card limits it.");
    if (isRed("cpu")) tryIt("Lower crowd, simulation or draw-distance settings if the game has them: a faster graphics card would not help with this.");
    if (!out.goal.fps && out.grade != "smooth" && out.steadyFps)
        tryIt("A frame cap near " + whole(*out.steadyFps) + " FPS would hold steady frames 95 % of the time. Ludoris does not set it.");
    if (has(findings, "D08")) tryIt("Play the same area again: hitches from shaders usually stop once they are built.");
    if (has(findings, "D14") || has(findings, "D09")) tryIt("After a long session, restart the game and see whether the speed comes back.");
    for (const auto& check : out.hardware)
        if (check.state == HardwareCheck::State::Below && !check.advice.empty()) tryIt(check.advice);

    // How sure.
    out.howSure.push_back(std::string(recordings.size() == 1 ? "Based on one recording" : "Based on " + std::to_string(recordings.size()) + " recordings") +
                          " (" + lengthText(pool.seconds) + ").");
    // About the processor line above, in the form it took: a range, one figure, or a lower bound.
    if (cpuRange) out.howSure.push_back("The processor side is a range: thread figures are averages over whole seconds.");
    else if (out.ceilings.cpuLow && out.ceilings.cpuHigh)
        out.howSure.push_back("The processor figure is approximate: thread figures are averages over whole seconds.");
    else if (out.ceilings.cpuLow) out.howSure.push_back("Threads were not sampled, so the processor side has only a lower bound.");
    if (static_cast<int>(recordings.size()) > pool.recordings)
        out.howSure.push_back(std::to_string(static_cast<int>(recordings.size()) - pool.recordings) +
                              " recording(s) no longer have their frames and are not in these figures.");
    return out;
}

}  // namespace ludoris::analysis::game
