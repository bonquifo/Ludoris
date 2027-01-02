#include "game_analysis.h"

#include "patterns.h"
#include "strengths.h"
#include "summary.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace ludoris::analysis::game {
namespace {

// What makes two recordings the same setup. The operating system build, the collector's details and the route do not:
// Windows updates often, and play is rarely a fixed route.
const std::vector<std::string>& splitFields() {
    static const std::vector<std::string> fields = {
        field::kBuild,       field::kResolution, field::kRenderScale, field::kQualityPreset, field::kUpscaler,
        field::kFrameGeneration, field::kRayTracing, field::kFrameCap, field::kVsync,        field::kGpu,
        field::kGpuVram,     field::kGpuDriver,  field::kFormFactor,  field::kCpu,           field::kRamCapacity,
        field::kRamSpeed,    field::kRamModules, field::kStorageClass, field::kStorageLink};
    return fields;
}

std::string at(const FieldMap& fields, const std::string& name) {
    const auto found = fields.find(name);
    return found == fields.end() ? std::string() : found->second;
}

// Fields both know and disagree on.
std::vector<std::string> disagreeing(const FieldMap& a, const FieldMap& b) {
    std::vector<std::string> out;
    for (const auto& name : splitFields()) {
        const std::string x = at(a, name), y = at(b, name);
        if (!x.empty() && !y.empty() && x != y) out.push_back(name);
    }
    return out;
}

std::string decimal(double v, int places) {
    char text[32];
    std::snprintf(text, sizeof text, "%.*f", places, v);
    return text;
}

std::string lengthText(double seconds) {
    const auto minutes = static_cast<long long>(std::llround(seconds / 60.0));
    if (minutes < 60) return std::to_string(minutes) + " min";
    return std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min";
}

int rank(const std::string& confidence) { return confidence == "observed" ? 3 : confidence == "likely" ? 2 : confidence == "possible" ? 1 : 0; }
int severityRank(const std::string& severity) { return severity == "warning" ? 2 : severity == "notice" ? 1 : 0; }

struct Pooled {
    std::vector<std::int64_t> bins;
    std::int64_t overflow = 0, count = 0;
    double overflowMs = 0;

    void add(const RecordingFacts& r) {
        if (bins.size() < r.histogram.size()) bins.resize(r.histogram.size(), 0);
        for (std::size_t i = 0; i < r.histogram.size(); ++i) {
            bins[i] += r.histogram[i];
            count += r.histogram[i];
        }
        overflow += r.overflowCount;
        count += r.overflowCount;
        overflowMs += r.overflowDurationMs;
    }
    // Nearest rank, read as the middle of its bin; frames of 100 ms or longer count as their mean.
    std::optional<double> percentile(double p) const {
        if (count == 0) return std::nullopt;
        const auto wanted = static_cast<std::int64_t>(std::ceil(p * static_cast<double>(count)));
        std::int64_t seen = 0;
        for (std::size_t i = 0; i < bins.size(); ++i) {
            seen += bins[i];
            if (seen >= wanted) return (static_cast<double>(i) + 0.5) * 0.25;
        }
        return overflow > 0 ? std::optional<double>(overflowMs / static_cast<double>(overflow)) : std::nullopt;
    }
    std::optional<double> onePercentLow() const {
        if (count < 100) return std::nullopt;
        const auto p99 = percentile(0.99);
        return p99 && *p99 > 0 ? std::optional<double>(1000.0 / *p99) : std::nullopt;
    }
};

Numbers numbersOf(const std::vector<const RecordingFacts*>& recordings) {
    Numbers n;
    Pooled pooled;
    std::int64_t stutters = 0, shownFrames = 0;
    double shownSeconds = 0, stalledSeconds = 0, stallCheckedSeconds = 0;
    const auto spread = [](std::optional<double>& low, std::optional<double>& high, double v) {
        if (!low || v < *low) low = v;
        if (!high || v > *high) high = v;
    };
    for (const auto* r : recordings) {
        ++n.recordings;
        n.seconds += r->activeSeconds;
        n.frames += r->frames;
        stutters += r->stutters;
        if (r->stallSeconds) {
            stalledSeconds += *r->stallSeconds;
            stallCheckedSeconds += r->activeSeconds;
        }
        if (r->longestStallMs && (!n.longestStallMs || *r->longestStallMs > *n.longestStallMs)) n.longestStallMs = r->longestStallMs;
        pooled.add(*r);
        if (r->shownFrames && r->shownSeconds) {
            shownFrames += *r->shownFrames;
            shownSeconds += *r->shownSeconds;
        }
        if (r->activeSeconds > 0) spread(n.lowestAvgFps, n.highestAvgFps, static_cast<double>(r->frames) / r->activeSeconds);
        Pooled own;
        own.add(*r);
        if (const auto low = own.onePercentLow()) spread(n.lowestLowFps, n.highestLowFps, *low);
    }
    // Total frames over total time, never a mean of each recording's average.
    if (n.seconds > 0) {
        n.avgFps = static_cast<double>(n.frames) / n.seconds;
        n.stuttersPerHour = static_cast<double>(stutters) / (n.seconds / 3600.0);
    }
    if (stallCheckedSeconds > 0) n.stallShare = stalledSeconds / stallCheckedSeconds;
    n.p50Ms = pooled.percentile(0.5);
    n.p95Ms = pooled.percentile(0.95);
    n.p99Ms = pooled.percentile(0.99);
    n.onePercentLowFps = pooled.onePercentLow();
    if (shownSeconds > 0) n.shownFps = static_cast<double>(shownFrames) / shownSeconds;
    return n;
}

const RuleSeen* seen(const RecordingFacts& r, const std::string& rule) {
    for (const auto& s : r.rules)
        if (s.ruleId == rule) return &s;
    return nullptr;
}

std::vector<RuleRow> rulesOf(const std::vector<const RecordingFacts*>& recordings, const GameRulesConfig& config) {
    std::map<std::string, std::string> titles;
    for (const auto* r : recordings)
        for (const auto& s : r->rules) titles.emplace(s.ruleId, s.title);
    double totalSeconds = 0;
    for (const auto* r : recordings) totalSeconds += r->activeSeconds;

    std::vector<RuleRow> out;
    for (const auto& [id, title] : titles) {
        RuleRow row;
        row.ruleId = id;
        row.title = title;
        row.total = static_cast<int>(recordings.size());
        double triggeredSeconds = 0, best = -1;
        std::map<std::string, int> confidences, classifications;
        for (const auto* r : recordings) {
            const RuleSeen* s = seen(*r, id);
            if (!s || s->state == "not_evaluable") continue;
            ++row.evaluated;
            if (s->state != "triggered") continue;
            ++row.triggered;
            triggeredSeconds += r->activeSeconds;
            ++confidences[s->confidence];
            ++classifications[s->classification];
            if (severityRank(s->severity) >= severityRank(row.severity)) row.severity = s->severity;
            const double weight = s->share * r->activeSeconds + 1e-6 * rank(s->confidence);
            if (weight > best) {
                best = weight;
                row.clearestSession = r->sessionId;
                row.plain = s->plain;
            }
        }
        // The most common confidence; a tie takes the lower one.
        int most = 0;
        for (const auto& [confidence, n] : confidences)
            if (n > most || (n == most && rank(confidence) < rank(row.confidence))) {
                most = n;
                row.confidence = confidence;
            }
        most = 0;
        for (const auto& [classification, n] : classifications)
            if (n > most) {
                most = n;
                row.classification = classification;
            }
        row.share = totalSeconds > 0 ? triggeredSeconds / totalSeconds : 0;
        if (row.triggered == 0) row.status = row.evaluated == 0 ? RuleStatus::CannotCheck : RuleStatus::NotSeen;
        else if (row.triggered >= config.recurringMinRecordings &&
                 (row.triggered >= config.recurringShare * row.total || row.share >= config.recurringShare))
            row.status = RuleStatus::Recurring;
        else row.status = row.triggered == 1 ? RuleStatus::SeenOnce : RuleStatus::Occasional;
        out.push_back(std::move(row));
    }
    std::stable_sort(out.begin(), out.end(), [](const RuleRow& a, const RuleRow& b) {
        if (a.status != b.status) return static_cast<int>(a.status) < static_cast<int>(b.status);
        if (severityRank(a.severity) != severityRank(b.severity)) return severityRank(a.severity) > severityRank(b.severity);
        if (a.share != b.share) return a.share > b.share;
        return a.ruleId < b.ruleId;
    });
    return out;
}

std::string experimentFor(const std::string& rule) {
    static const std::map<std::string, std::string> table = {{"D01", "gpu_limit"},     {"D02", "cpu_limit"},    {"D03", "cpu_limit"},
                                                             {"D05", "vram"},          {"D06", "loading"},      {"D08", "shader"},
                                                             {"D09", "memory_growth"}, {"D11", "display_cap"},  {"D13", "display_cap"},
                                                             {"D12", "interference"},  {"D15", "interference"}};
    const auto found = table.find(rule);
    return found == table.end() ? std::string() : found->second;
}

std::string paceName(const std::string& pace) {
    return pace == "gpu" ? "The graphics card" : pace == "cpu" ? "The processor side" : "A frame cap or vertical sync";
}

void writeVerdict(GameAnalysis& a, const SetupChoice& choice) {
    const Numbers& n = a.numbers;
    const std::string where = choice.kind == SetupChoice::Kind::All        ? "with all settings mixed"
                              : a.shown && *a.shown == a.currentSetup     ? "with the current build and settings"
                                                                           : "with an earlier setup";
    if (n.recordings == 1) a.verdict.push_back("Based on one recording (" + lengthText(n.seconds) + ") on this PC " + where + ".");
    else a.verdict.push_back("Across " + std::to_string(n.recordings) + " recordings (" + lengthText(n.seconds) + ") on this PC " + where + ".");

    if (a.paceCount > 0 && n.recordings == 1) a.verdict.push_back(paceName(a.paceBy) + " set the pace.");
    else if (a.paceCount > 0)
        a.verdict.push_back(paceName(a.paceBy) + " set the pace in " + std::to_string(a.paceCount) + " of " + std::to_string(a.paceTotal) + ".");
    else a.verdict.push_back("What set the pace could not be determined.");

    if (n.avgFps) {
        std::string text = "It drew " + decimal(*n.avgFps, 0) + " frames a second on average";
        const auto generated = std::find_if(a.rules.begin(), a.rules.end(), [](const RuleRow& r) { return r.ruleId == "D16"; });
        if (generated != a.rules.end() && generated->triggered > 0)
            text += ", generated frames included (frame generation was on in " + std::to_string(generated->triggered) + " of " +
                    std::to_string(generated->total) + ")";
        if (n.onePercentLowFps) text += ", with a 1 % low of " + decimal(*n.onePercentLowFps, 0);
        a.verdict.push_back(text + ".");
    }
    if (!a.weaknesses.empty()) a.verdict.push_back("Main weakness: " + a.weaknesses.front().text);
    if (!a.strengths.empty()) a.verdict.push_back("Main strength: " + a.strengths.front().text);

    // The biggest open question, and the guided experiment that would answer it.
    if (a.paceCount == 0) a.openQuestion = "gpu_limit";
    else
        for (const auto& r : a.rules) {
            if ((r.status != RuleStatus::Recurring && r.status != RuleStatus::Occasional && r.status != RuleStatus::SeenOnce) ||
                r.confidence != "possible" || experimentFor(r.ruleId).empty())
                continue;
            a.openQuestion = experimentFor(r.ruleId);
            break;
        }
}

}  // namespace

const char* ruleStatusName(RuleStatus status) {
    switch (status) {
        case RuleStatus::Recurring: return "recurring";
        case RuleStatus::Occasional: return "occasional";
        case RuleStatus::SeenOnce: return "seen_once";
        case RuleStatus::GoneAfterChange: return "gone_after_change";
        case RuleStatus::NotSeen: return "not_seen";
        case RuleStatus::CannotCheck: break;
    }
    return "cannot_check";
}

std::string fieldTitle(const std::string& name) {
    static const std::map<std::string, std::string> titles = {
        {field::kBuild, "Game build"},          {field::kResolution, "Resolution"},          {field::kRenderScale, "Render scale"},
        {field::kQualityPreset, "Quality"},     {field::kUpscaler, "Upscaler"},              {field::kFrameGeneration, "Frame generation"},
        {field::kRayTracing, "Ray tracing"},    {field::kFrameCap, "Frame cap"},             {field::kVsync, "VSync"},
        {field::kGpu, "Graphics card"},         {field::kGpuVram, "Video memory"},           {field::kGpuDriver, "Graphics driver"},
        {field::kFormFactor, "Kind of PC"},     {field::kCpu, "Processor"},                  {field::kRamCapacity, "Memory"},
        {field::kRamSpeed, "Memory speed"},     {field::kRamModules, "Memory modules"},      {field::kStorageClass, "Game's drive"},
        {field::kStorageLink, "Drive link"}};
    const auto found = titles.find(name);
    return found == titles.end() ? name : found->second;
}

GameAnalysis analyzeGame(std::vector<RecordingFacts> recordings, const SetupChoice& choice, const GameRulesConfig& config,
                         const GameContext& context) {
    GameAnalysis out;
    out.version = kGameRulesVersion;
    out.method = "Average frames a second is all frames over all recorded time. Percentiles and the 1 % low come from the "
                 "recordings' frame-time histograms added together, in steps of 0.25 ms; frames of 100 ms or longer count as their mean.";
    std::sort(recordings.begin(), recordings.end(), [](const RecordingFacts& a, const RecordingFacts& b) {
        return a.startUtc != b.startUtc ? a.startUtc > b.startUtc : a.sessionId < b.sessionId;
    });

    std::vector<const RecordingFacts*> included;   // newest first
    for (const auto& r : recordings) {
        if (r.imported) out.otherPcs.push_back(r.sessionId);
        else if (r.leftOutByPlayer) out.leftOut.push_back({r.sessionId, "left out by you"});
        else if (r.frames == 0 || r.activeSeconds <= 0) out.leftOut.push_back({r.sessionId, "no frames were recorded"});
        else if (r.activeSeconds < config.minRecordingSeconds) out.leftOut.push_back({r.sessionId, "shorter than 2 minutes"});
        else included.push_back(&r);
    }
    if (included.empty()) return out;

    // Newest first: each recording joins the first setup nothing it knows disagrees with.
    std::vector<std::vector<const RecordingFacts*>> members;
    std::map<std::string, int> setupOf;
    for (const auto* r : included) {
        std::size_t i = 0;
        for (; i < out.setups.size(); ++i)
            if (out.setups[i].detailed == r->detailed && disagreeing(out.setups[i].fields, r->fields).empty()) break;
        if (i == out.setups.size()) {
            Setup setup;
            setup.detailed = r->detailed;
            out.setups.push_back(std::move(setup));
            members.emplace_back();
        }
        Setup& setup = out.setups[i];
        for (const auto& [name, v] : r->fields) setup.fields.emplace(name, v);
        setup.sessions.push_back(r->sessionId);
        setup.seconds += r->activeSeconds;
        if (at(r->fields, field::kResolution).empty()) ++setup.unstated;
        members[i].push_back(r);
        setupOf[r->sessionId] = static_cast<int>(i);
    }
    // The current setup is that of the newest recording; detailed runs are follow-ups, so a normal one is preferred.
    out.currentSetup = 0;
    for (std::size_t i = 0; i < out.setups.size(); ++i)
        if (!out.setups[i].detailed) {
            out.currentSetup = static_cast<int>(i);
            break;
        }
    if (out.currentSetup != 0) {
        const auto from = static_cast<std::ptrdiff_t>(out.currentSetup);
        std::rotate(out.setups.begin(), out.setups.begin() + from, out.setups.begin() + from + 1);
        std::rotate(members.begin(), members.begin() + from, members.begin() + from + 1);
        for (std::size_t i = 0; i < members.size(); ++i)
            for (const auto* r : members[i]) setupOf[r->sessionId] = static_cast<int>(i);
        out.currentSetup = 0;
    }
    for (std::size_t i = 0; i < out.setups.size(); ++i) {
        Setup& setup = out.setups[i];
        setup.numbers = numbersOf(members[i]);
        if (static_cast<int>(i) == out.currentSetup) continue;
        const FieldMap& current = out.setups[static_cast<std::size_t>(out.currentSetup)].fields;
        for (const auto& name : disagreeing(current, setup.fields))
            setup.differences.push_back({name, at(current, name), at(setup.fields, name)});
    }

    // The trend over time, with what changed since the recording before.
    const RecordingFacts* before = nullptr;
    for (auto r = included.rbegin(); r != included.rend(); ++r) {
        TrendPoint point;
        point.sessionId = (*r)->sessionId;
        point.startUtc = (*r)->startUtc;
        point.avgFps = static_cast<double>((*r)->frames) / (*r)->activeSeconds;
        Pooled own;
        own.add(**r);
        point.onePercentLowFps = own.onePercentLow();
        if (before) point.changed = disagreeing(before->fields, (*r)->fields);
        point.setup = setupOf[(*r)->sessionId];
        out.trend.push_back(std::move(point));
        before = *r;
    }

    std::vector<const RecordingFacts*> shown;
    if (choice.kind == SetupChoice::Kind::All) shown = included;
    else {
        const int index = choice.kind == SetupChoice::Kind::Current ? out.currentSetup
                                                                    : std::clamp(choice.index, 0, static_cast<int>(out.setups.size()) - 1);
        out.shown = index;
        shown = members[static_cast<std::size_t>(index)];
    }
    out.numbers = numbersOf(shown);
    for (const auto* r : shown) out.sessions.push_back(r->sessionId);
    out.rules = rulesOf(shown, config);

    // Compared with the setup before the current one.
    if (out.shown && *out.shown == out.currentSetup && out.setups.size() > 1) {
        const std::size_t previous = out.currentSetup == 0 ? 1 : 0;
        const Setup& old = out.setups[previous];
        const Numbers& now = out.numbers;
        for (const auto& d : old.differences) {
            const auto worded = [&](const std::string& value) {
                if (d.field == field::kUpscaler)
                    if (const auto mode = parseEnum<UpscalerMode>(value)) return upscalerName(*mode);
                return value;
            };
            out.whatChanged.push_back(fieldTitle(d.field) + " changed" +
                                      (d.field == field::kBuild ? std::string(".")
                                                                : ": " + worded(d.other) + " before, " + worded(d.current) + " now."));
        }
        const auto change = [&](const std::string& what, const std::optional<double>& was, const std::optional<double>& is) {
            if (was && is) out.whatChanged.push_back(what + ": " + decimal(*was, 0) + " before, " + decimal(*is, 0) + " now.");
        };
        change("Average frames a second", old.numbers.avgFps, now.avgFps);
        change("1 % low", old.numbers.onePercentLowFps, now.onePercentLowFps);
        change("Stutters an hour", old.numbers.stuttersPerHour, now.stuttersPerHour);
        const auto oldRules = rulesOf(members[previous], config);
        for (auto& row : out.rules) {
            const auto was = std::find_if(oldRules.begin(), oldRules.end(), [&](const RuleRow& r) { return r.ruleId == row.ruleId; });
            const bool always = was != oldRules.end() && was->evaluated > 0 && was->triggered == was->evaluated;
            if (always && row.triggered == 0 && row.evaluated >= 2) {
                row.status = RuleStatus::GoneAfterChange;
                out.whatChanged.push_back("No longer seen: " + row.title + ".");
            } else if (row.triggered > 0 && was != oldRules.end() && was->evaluated > 0 && was->triggered == 0) {
                out.whatChanged.push_back("New: " + row.title + ".");
            }
        }
    }

    for (const auto& r : out.rules)
        if (r.status == RuleStatus::Recurring && r.ruleId != "D16")   // a setting, not a weakness
            out.weaknesses.push_back({r.ruleId,
                                      r.title + " (" + r.confidence + "), in " + std::to_string(r.triggered) + " of " +
                                          std::to_string(r.total) + " recordings.",
                                      {r.clearestSession},
                                      {r.ruleId},
                                      {}});
    auto strengths = strengthsOf(shown, out.numbers, out.rules, config);
    out.strengths = std::move(strengths.items);
    out.strengthsNote = std::move(strengths.note);
    out.patterns = stutterPatterns(shown, included, context);

    std::map<std::string, int> paces;
    for (const auto* r : shown)
        if (r->pace != "not_determined") ++paces[r->pace];
    out.paceTotal = static_cast<int>(shown.size());
    for (const auto& [pace, n] : paces)
        if (n > out.paceCount) {
            out.paceCount = n;
            out.paceBy = pace;
        }
    writeVerdict(out, choice);
    out.summary = summarise(shown, out.numbers, out.rules);
    return out;
}

}  // namespace ludoris::analysis::game
