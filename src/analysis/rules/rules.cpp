#include "rules.h"

#include "../metrics/stat_util.h"
#include "../windows/window_features.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>

namespace ludoris::analysis {

nlohmann::json rulesConfigDocument(const RulesConfig& config) {
    return nlohmann::json{{"schema", kRulesSchema}, {"version", kRulesVersion}, {"thresholds", config}};
}

void to_json(nlohmann::json& j, const RuleOutcome& r) {
    nlohmann::json evidence = nlohmann::json::array();
    for (const auto& e : r.evidence)
        evidence.push_back({{"metric", e.metric}, {"statistic", e.statistic}, {"value", e.value}, {"unit", e.unit},
                            {"source", e.source}, {"scope", e.scope}, {"startNs", e.startNs}, {"endNs", e.endNs},
                            {"role", e.supporting ? "supporting" : "contradicting"}});
    j = nlohmann::json{{"ruleId", r.ruleId}, {"title", r.title}, {"state", ruleStateName(r.state)}, {"classification", r.classification},
                       {"confidence", r.confidence}, {"severity", r.severity}, {"reason", r.reason}, {"evidence", evidence},
                       {"alternatives", r.alternatives}, {"limitations", r.limitations}, {"retest", r.retest},
                       {"mitigation", r.mitigation}, {"plain", r.plain}, {"technical", r.technical}, {"windows", r.windows},
                       {"coverage", r.coverage}};
    j["startNs"] = r.startNs ? nlohmann::json(*r.startNs) : nlohmann::json(nullptr);
    j["endNs"] = r.endNs ? nlohmann::json(*r.endNs) : nlohmann::json(nullptr);
}

bool windowIsCapped(const WindowFeatures& w, const RulesConfig& c) {
    if (w.configuredCapShare) {
        return *w.configuredCapShare > c.capClusterShare && (!w.gpuBusyRatio || *w.gpuBusyRatio < c.capGpuHeadroomRatio);
    }
    if (!(w.pacingShare && *w.pacingShare > c.pacingClusterShare && w.gpuBusyRatio && *w.gpuBusyRatio < c.pacingGpuHeadroomRatio))
        return false;
    // A constant workload paces frames as evenly as a limiter does. At a rate limiters are not usually set to, a thread
    // using nearly a whole core says it is the workload.
    const bool usualRate = !w.pacingRateFps || isCommonRate(*w.pacingRateFps);
    return usualRate || !(w.busiestThreadCores && *w.busiestThreadCores >= c.hotThreadCores);
}

namespace {

std::string fmt(double v, int decimals = 2) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
    return buf;
}

double medianOf(std::vector<double> v) { return v.empty() ? 0.0 : medianInPlace(v); }

RuleOutcome start(const char* id, const char* title) {
    RuleOutcome r;
    r.ruleId = id;
    r.title = title;
    return r;
}

RuleOutcome notEvaluable(RuleOutcome r, std::string why) {
    r.state = RuleState::NotEvaluable;
    r.classification = "not_evaluable";
    r.confidence = Confidence::Unavailable;
    r.plain = r.title + ": could not be checked. " + why;
    r.technical = "not_evaluable: " + why;
    r.reason = std::move(why);
    return r;
}

RuleOutcome notTriggered(RuleOutcome r, std::string checked) {
    r.state = RuleState::NotTriggered;
    r.classification = "not_triggered";
    r.confidence = Confidence::Observed;
    r.plain = r.title + ": the measured data did not meet the conditions for this check. This does not show there is no limit in other scenes or runs.";
    r.technical = "not_triggered: " + checked;
    r.reason = std::move(checked);
    return r;
}

// The windows a rule can be evaluated in and those that satisfy it.
struct Match {
    std::vector<const WindowFeatures*> evaluable;
    std::vector<const WindowFeatures*> hits;
    bool enough(const RulesConfig& c) const {
        const auto n = static_cast<std::int64_t>(hits.size());
        return n >= c.minRuleWindows && static_cast<double>(n) >= c.minRuleShare * static_cast<double>(evaluable.size());
    }
    void fill(RuleOutcome& r) const {
        r.state = RuleState::Triggered;
        for (const auto* w : hits) r.windows.push_back(w->index);
        r.coverage = evaluable.empty() ? 0.0 : static_cast<double>(hits.size()) / static_cast<double>(evaluable.size());
        if (!hits.empty()) {
            r.startNs = hits.front()->startNs;
            r.endNs = hits.back()->endNs;
        }
    }
};

Match match(const RuleInputs& in, const std::function<bool(const WindowFeatures&)>& hasData,
            const std::function<bool(const WindowFeatures&)>& holds) {
    Match m;
    for (const auto& w : in.windows) {
        if (!w.evaluable || !hasData(w)) continue;
        m.evaluable.push_back(&w);
        if (holds(w)) m.hits.push_back(&w);
    }
    return m;
}

// Median of a feature over the supporting windows, recorded as one evidence item.
void addMedian(RuleOutcome& r, const std::vector<const WindowFeatures*>& windows,
               const std::function<std::optional<double>(const WindowFeatures&)>& get, const char* metric, const char* unit,
               const char* source, const char* scope, bool supporting = true) {
    std::vector<double> v;
    for (const auto* w : windows)
        if (const auto x = get(*w)) v.push_back(*x);
    if (v.empty()) return;
    r.evidence.push_back(RuleEvidence{metric, "median of window medians", medianOf(std::move(v)), unit, source, scope,
                                      windows.front()->startNs, windows.back()->endNs, supporting});
}

bool anyEvaluable(const RuleInputs& in) {
    return std::any_of(in.windows.begin(), in.windows.end(), [](const WindowFeatures& w) { return w.evaluable; });
}

constexpr const char* kNoWindows = "No window had at least 60 valid frames and 90% coverage.";

RuleOutcome d01(const RuleInputs& in) {
    auto r = start("D01", "GPU rendering limit");
    const auto& c = in.config;
    if (!in.session.hasFrames || !anyEvaluable(in)) return notEvaluable(std::move(r), kNoWindows);
    if (!in.session.attributionVerified) return notEvaluable(std::move(r), "The frame stream was not verified as rendering on the selected adapter.");
    if (in.session.capMode == CapMode::Capped && !in.session.capFps)
        return notEvaluable(std::move(r), "A frame cap was declared without its value, so capped periods cannot be excluded.");
    const auto m = match(in,
        [&](const WindowFeatures& w) { return w.gpuBusyRatio && w.gpuUtilPercent && !windowIsCapped(w, c); },
        [&](const WindowFeatures& w) { return *w.gpuBusyRatio >= c.gpuBusyRatioHigh && *w.gpuUtilPercent >= c.gpuUtilHighPercent; });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No uncapped window had both per-frame GPU busy time and device utilization.");
    if (!m.enough(c)) return notTriggered(std::move(r), "GPU busy share >= " + fmt(c.gpuBusyRatioHigh) + " with utilization >= " + fmt(c.gpuUtilHighPercent, 0) + "% held in " + std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " windows.");
    m.fill(r);
    r.classification = "gpu_limited";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.gpuBusyRatio; }, "gpu_busy_share_of_frame_time", "ratio", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.gpuUtilPercent; }, "gpu_utilization", "percent", "nvml", "device");
    std::vector<const WindowFeatures*> contested;
    for (const auto* w : m.hits)
        if (w->otherGpuPercent && *w->otherGpuPercent >= c.otherGpuPercent) contested.push_back(w);
    if (!contested.empty()) {
        addMedian(r, contested, [](const WindowFeatures& w) { return w.otherGpuPercent; }, "gpu_use_outside_the_game", "percent", "nvml", "device", false);
        if (contested.size() * 2 >= m.hits.size()) r.confidence = Confidence::Inconclusive;
    }
    r.alternatives = {"A frame cap, VSync or a full render queue can look similar.", "Other programs using the same GPU.", "The GPU waiting on data it was not given (asynchronous overlap)."};
    r.limitations = {"One run cannot show that lowering GPU load changes the frame rate; only a matched retest can.", "Utilization is a device-wide driver figure."};
    r.retest = "Lower the render resolution (or render scale) only, then record the same scene again.";
    r.mitigation = "If the retest raises the frame rate, lower render scale, ray tracing or shadow quality.";
    r.plain = "The graphics card was busy for most of each frame, so it is likely the part setting the frame rate in these periods.";
    r.technical = "Median gpuBusy/frame interval and NVML utilization met the thresholds in " + std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " uncapped windows.";
    return r;
}

RuleOutcome d02(const RuleInputs& in) {
    auto r = start("D02", "CPU-side limit");
    const auto& c = in.config;
    if (!in.session.hasFrames || !anyEvaluable(in)) return notEvaluable(std::move(r), kNoWindows);
    if (in.session.capMode == CapMode::Capped && !in.session.capFps)
        return notEvaluable(std::move(r), "A frame cap was declared without its value, so capped periods cannot be excluded.");
    const auto corroborated = [&](const WindowFeatures& w) {
        return (w.cpuBusyRatio && *w.cpuBusyRatio >= c.cpuBusyRatioHigh) || (w.busiestThreadCores && *w.busiestThreadCores >= c.hotThreadCores);
    };
    const auto m = match(in,
        [&](const WindowFeatures& w) { return w.gpuBusyRatio && (w.cpuBusyRatio || w.busiestThreadCores) && !windowIsCapped(w, c); },
        [&](const WindowFeatures& w) { return *w.gpuBusyRatio <= c.gpuBusyRatioLow && corroborated(w); });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No uncapped window had GPU busy time together with a CPU-side signal.");
    if (!m.enough(c)) return notTriggered(std::move(r), "GPU busy share <= " + fmt(c.gpuBusyRatioLow) + " with a CPU-side signal held in " + std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " windows.");
    m.fill(r);
    r.classification = "cpu_side";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.gpuBusyRatio; }, "gpu_busy_share_of_frame_time", "ratio", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.cpuBusyRatio; }, "cpu_busy_share_of_frame_time", "ratio", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.busiestThreadCores; }, "busiest_thread_cpu", "cores",
              in.session.detailedThreads ? "etw" : "win32", "thread");
    r.alternatives = {"A frame limiter inside the game or driver that was not declared.", "Waiting on storage or synchronization.", "Background programs competing for the processor."};
    r.limitations = {"CPU-side includes software and scheduling costs; it does not by itself mean a faster processor would help.", "Declare any frame cap in the test conditions, or this can be a cap."};
    r.retest = "Record the same scene with only the render resolution lowered; little change supports a CPU-side limit.";
    r.mitigation = "If confirmed, try lowering simulation, crowd or draw-distance settings if the game has them.";
    r.plain = "The graphics card waited for much of each frame while the processor side was busy, so the frame rate is likely set on the CPU side (software or scheduling) in these periods.";
    r.technical = "Median gpuBusy/interval at or below the threshold with cpuBusy or a hot thread in " + std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " uncapped windows.";
    return r;
}

RuleOutcome d03(const RuleInputs& in) {
    auto r = start("D03", "One thread near a full core");
    const auto& c = in.config;
    if (!in.session.detailedThreads && !in.session.threadsSampled)
        return notEvaluable(std::move(r), "Per-thread processor use was not recorded (it needs thread sampling, or a detailed run).");
    const auto m = match(in,
        [](const WindowFeatures& w) { return w.busiestThreadCores.has_value(); },
        [&](const WindowFeatures& w) { return w.slow && *w.busiestThreadCores >= c.hotThreadCoresD03; });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No window had per-thread CPU time.");
    if (static_cast<std::int64_t>(m.hits.size()) < c.minRuleWindows) return notTriggered(std::move(r), "No repeated slow windows with a thread at or above " + fmt(c.hotThreadCoresD03) + " cores.");
    m.fill(r);
    r.classification = "hot_thread";
    r.severity = Severity::Notice;
    // One-second samples cannot show what a thread did within a frame, so they never reach more than "Possible".
    r.confidence = in.session.detailedThreads ? Confidence::Likely : Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.busiestThreadCores; }, "busiest_thread_cpu", "cores",
              in.session.detailedThreads ? "etw" : "win32", "thread");
    r.alternatives = {"Worker synchronization.", "Background load on the same logical processor."};
    r.limitations = {"What that thread does inside the game is not known."};
    if (!in.session.detailedThreads) r.limitations.push_back("Thread figures are averages over whole seconds.");
    r.retest = "Repeat the same scene with background programs you chose to close.";
    r.mitigation = "Lowering CPU-heavy settings can reduce the work of that thread.";
    r.plain = "In slow periods one of the game's threads used nearly a whole processor core.";
    r.technical = "Busiest target thread at or above the threshold in " + std::to_string(m.hits.size()) + " slow windows.";
    return r;
}

RuleOutcome d04(const RuleInputs& in) {
    auto r = start("D04", "System memory pressure");
    const auto& c = in.config;
    const auto pressed = [&](const WindowFeatures& w) {
        return (w.availableRamRatio && *w.availableRamRatio <= c.availableRatioLow) || (w.commitRatio && *w.commitRatio >= c.commitRatioHigh);
    };
    const auto m = match(in, [](const WindowFeatures& w) { return w.availableRamRatio || w.commitRatio; },
                         [&](const WindowFeatures& w) { return pressed(w); });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No window had system memory readings and enough frames.");
    const bool overlapsSlow = std::any_of(m.hits.begin(), m.hits.end(), [](const WindowFeatures* w) { return w->slow; });
    if (static_cast<std::int64_t>(m.hits.size()) < c.minRuleWindows || !overlapsSlow)
        return notTriggered(std::move(r), "Low available memory or a high commit ratio was not sustained together with slow periods.");
    m.fill(r);
    r.classification = "ram_pressure";
    r.severity = Severity::Warning;
    r.confidence = Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.availableRamRatio; }, "available_memory_share", "ratio", "win32", "system");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.commitRatio; }, "commit_ratio", "ratio", "win32", "system");
    double faults = 0;
    for (const auto* w : m.hits) faults += w->hardFaults.value_or(0.0);
    if (faults > 0) {
        r.confidence = Confidence::Likely;
        r.evidence.push_back(RuleEvidence{"hard_page_faults", "sum", faults, "count", "etw", "process", *r.startNs, *r.endNs, true});
    }
    r.alternatives = {"Other programs using memory at the same time.", "File caching that Windows can release."};
    r.limitations = {"Without hard page faults this shows pressure and timing, not that paging caused the slow frames."};
    r.retest = "Close programs you choose, then record the same scene again.";
    r.mitigation = "Free memory before playing, or add capacity if repeated runs show the same pressure.";
    r.plain = "Windows was low on memory while the game was running slowly.";
    r.technical = "Available share or commit ratio crossed its threshold in " + std::to_string(m.hits.size()) + " windows overlapping slow periods.";
    return r;
}

RuleOutcome d05(const RuleInputs& in) {
    auto r = start("D05", "Video memory headroom");
    const auto& c = in.config;
    if (!in.session.deviceVramCapacityBytes || *in.session.deviceVramCapacityBytes <= 0)
        return notEvaluable(std::move(r), "The video memory capacity of the adapter is not known for this session.");
    const double capacity = *in.session.deviceVramCapacityBytes;
    const auto m = match(in, [](const WindowFeatures& w) { return w.processVramBytes || w.deviceVramBytes; },
                         [&](const WindowFeatures& w) {
                             const double used = std::max(w.processVramBytes.value_or(0.0), w.deviceVramBytes.value_or(0.0));
                             return used >= c.vramHeadroomRatio * capacity;
                         });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No window had video memory readings and enough frames.");
    if (static_cast<std::int64_t>(m.hits.size()) < c.minRuleWindows)
        return notTriggered(std::move(r), "Device video memory stayed below " + fmt(100 * c.vramHeadroomRatio, 0) + "% of capacity.");
    m.fill(r);
    r.classification = "low_vram_headroom";
    r.severity = Severity::Info;
    r.confidence = Confidence::Observed;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.deviceVramBytes; }, "device_video_memory_used", "bytes", "nvml", "device");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.processVramBytes; }, "game_dedicated_video_memory", "bytes", "pdh", "process");
    r.alternatives = {"Driver reservations and other programs.", "Assets the game keeps cached on purpose."};
    r.limitations = {"No residency or eviction data is collected, so this cannot show that video memory caused slow frames."};
    r.retest = "Lower texture quality only, then record the same scene again.";
    r.mitigation = "If the retest removes stutter, keep the lower texture setting.";
    r.plain = "Little video memory was left free. That alone does not show it slowed the game.";
    r.technical = "Device or process dedicated usage at or above the headroom threshold.";
    if (in.session.pagedBytesTotal) {
        const double paged = *in.session.pagedBytesTotal;
        r.evidence.push_back(RuleEvidence{"graphics_memory_paged", "sum", paged, "bytes", "etw", "process", *r.startNs, *r.endNs, paged > 0});
        addMedian(r, m.hits, [](const WindowFeatures& w) { return w.pagedBytes; }, "graphics_memory_paged_in_window", "bytes", "etw", "process");
        r.limitations = {"Graphics memory being moved is not matched to single slow frames."};
        r.plain = paged > 0 ? "Little video memory was left free and graphics memory was moved in or out during the recording."
                            : "Little video memory was left free, but no graphics memory was moved in or out, so it may not have mattered.";
    }
    return r;
}

std::vector<const HitchContext*> hitchesWhere(const RuleInputs& in, const std::function<bool(const HitchContext&)>& pred) {
    std::vector<const HitchContext*> out;
    for (const auto& h : in.hitches)
        if (pred(h)) out.push_back(&h);
    return out;
}

void fillHitches(RuleOutcome& r, const std::vector<const HitchContext*>& hits, std::size_t total) {
    r.state = RuleState::Triggered;
    r.coverage = total == 0 ? 0.0 : static_cast<double>(hits.size()) / static_cast<double>(total);
    r.startNs = hits.front()->startNs;
    r.endNs = hits.back()->endNs;
    for (const auto* h : hits)
        r.evidence.push_back(RuleEvidence{"hitch_peak", "longest frame", h->peakMs, "ms", "presentmon", "process", h->startNs, h->endNs, true});
}

RuleOutcome d06(const RuleInputs& in) {
    auto r = start("D06", "Storage or streaming stall");
    const auto& c = in.config;
    if (!in.session.hasFrames) return notEvaluable(std::move(r), "No frames were recorded.");
    if (static_cast<std::int64_t>(in.hitches.size()) < c.minRepeatedHitches)
        return notTriggered(std::move(r), "Fewer than " + std::to_string(c.minRepeatedHitches) + " hitches were found.");
    if (!in.session.detailedIo) {
        r.state = RuleState::Triggered;
        r.classification = "storage_stall_unconfirmed";
        r.confidence = Confidence::Inconclusive;
        r.startNs = in.hitches.front().startNs;
        r.endNs = in.hitches.back().endNs;
        r.evidence.push_back(RuleEvidence{"hitch_count", "count", static_cast<double>(in.hitches.size()), "count", "presentmon", "process", *r.startNs, *r.endNs, true});
        r.limitations = {"Without a detailed run the game's own disk activity around each hitch is unknown."};
        r.alternatives = {"Shader compilation.", "Game logic or synchronization.", "Unrelated programs."};
        r.retest = "Record a detailed run of the same route.";
        r.mitigation = "None suggested without evidence.";
        r.plain = "There were repeated hitches, but this recording cannot tell whether storage caused them. A detailed run is needed.";
        r.technical = "Repeated hitches; baseline collection has no per-process I/O timing.";
        return r;
    }
    const auto hits = hitchesWhere(in, [&](const HitchContext& h) {
        return (h.ioLatencyMs && *h.ioLatencyMs >= c.diskLatencySlowMs) || (h.ioReadBytes && *h.ioReadBytes >= c.hitchIoBytes) ||
               (h.hardFaults && *h.hardFaults > 0);
    });
    if (static_cast<std::int64_t>(hits.size()) < c.minRepeatedHitches)
        return notTriggered(std::move(r), "Disk reads, latency or hard faults did not repeatedly coincide with hitches.");
    fillHitches(r, hits, in.hitches.size());
    r.classification = "storage_stall";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Possible;
    for (const auto* h : hits) {
        if (h->ioReadBytes) r.evidence.push_back(RuleEvidence{"game_read_bytes_near_hitch", "sum", *h->ioReadBytes, "bytes", "etw", "process", h->startNs, h->endNs, true});
        if (h->ioLatencyMs) r.evidence.push_back(RuleEvidence{"disk_read_latency_near_hitch", "mean", *h->ioLatencyMs, "ms", "etw", "process", h->startNs, h->endNs, true});
        if (h->hardFaults && *h->hardFaults > 0) r.evidence.push_back(RuleEvidence{"hard_page_faults_near_hitch", "sum", *h->hardFaults, "count", "etw", "process", h->startNs, h->endNs, true});
    }
    r.alternatives = {"Shader compilation.", "Cached reads that only coincide.", "Unrelated disk load."};
    r.limitations = {"Coincidence in time is not proof of cause."};
    if (const auto share = in.session.gameDataReadShare) {
        r.evidence.push_back(RuleEvidence{"game_folder_read_share", "share of bytes read over the recording", *share, "ratio", "etw",
                                          "process", *r.startNs, *r.endNs, *share >= 0.5});
        if (*share < 0.5) r.alternatives.push_back("Most of what was read came from outside the game's folder, not from its game data.");
    }
    r.retest = "Repeat the same route twice: once right after restarting the game and once again.";
    r.mitigation = "If stalls follow first-time loading only, no hardware change is indicated.";
    r.plain = "Several hitches happened while the game was reading data.";
    r.technical = "I/O latency, read volume or hard faults within 100 ms of " + std::to_string(hits.size()) + " of " + std::to_string(in.hitches.size()) + " hitches.";
    return r;
}

RuleOutcome d07(const RuleInputs& in) {
    auto r = start("D07", "Synchronization or wait stall");
    const auto& c = in.config;
    if (!in.session.hasFrames) return notEvaluable(std::move(r), "No frames were recorded.");
    if (static_cast<std::int64_t>(in.hitches.size()) < c.minRepeatedHitches)
        return notTriggered(std::move(r), "Fewer than " + std::to_string(c.minRepeatedHitches) + " hitches were found.");
    const bool gpuData = in.session.gpuBusyRatioMedian.has_value() &&
                         std::any_of(in.hitches.begin(), in.hitches.end(), [](const HitchContext& h) { return h.gpuBusyRatio.has_value(); });
    const bool waitData = std::any_of(in.hitches.begin(), in.hitches.end(), [](const HitchContext& h) { return h.waitMs.has_value(); });
    if (!gpuData && !waitData) return notEvaluable(std::move(r), "Neither GPU busy time nor thread wait data was available around the hitches.");
    const auto hits = hitchesWhere(in, [&](const HitchContext& h) {
        const bool collapse = gpuData && h.gpuBusyRatio && *h.gpuBusyRatio <= c.gpuCollapseRatio && *in.session.gpuBusyRatioMedian >= c.gpuNormalRatio;
        const bool waited = h.waitMs && *h.waitMs >= 0.5 * h.peakMs;
        return collapse || waited;
    });
    if (static_cast<std::int64_t>(hits.size()) < c.minRepeatedHitches)
        return notTriggered(std::move(r), "Hitches did not repeatedly show an idle GPU or long waits.");
    fillHitches(r, hits, in.hitches.size());
    r.classification = "wait_stall";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Possible;
    for (const auto* h : hits) {
        if (h->gpuBusyRatio) r.evidence.push_back(RuleEvidence{"gpu_busy_share_in_hitch", "median", *h->gpuBusyRatio, "ratio", "presentmon", "process", h->startNs, h->endNs, true});
        if (h->waitMs) r.evidence.push_back(RuleEvidence{"thread_ready_time_near_hitch", "sum", *h->waitMs, "ms", "etw", "thread", h->startNs, h->endNs, true});
    }
    r.alternatives = {"Frame limiting or input pacing.", "Lock contention inside the game.", "Background scheduling."};
    r.limitations = {"Which dependency the game waited on cannot be identified."};
    r.retest = "Record the same route again to see whether the stalls repeat at the same places.";
    r.mitigation = "If it repeats, report it to the game developer; it is not a hardware limit.";
    r.plain = "During some hitches the graphics card was mostly idle, so the game was probably waiting on something else.";
    r.technical = "GPU-busy collapse or long ready time in " + std::to_string(hits.size()) + " of " + std::to_string(in.hitches.size()) + " hitches.";
    if (in.session.topWakePair) {
        r.technical += " Most frequent wake-up between the game's threads: " + *in.session.topWakePair + ".";
        r.limitations = {"Wake-ups are counted over the whole recording; which one a particular stall waited for cannot be identified."};
    }
    return r;
}

RuleOutcome d08(const RuleInputs& in) {
    auto r = start("D08", "Shader or pipeline compilation stall");
    const auto& c = in.config;
    const auto& s = in.session;
    if (!s.shaderCacheBytesGrown && !s.gameCacheWriteBytes)
        return notEvaluable(std::move(r), "The graphics driver's shader caches were not measured in this recording.");
    const double grown = s.shaderCacheBytesGrown.value_or(0.0);
    const double written = s.gameCacheWriteBytes.value_or(0.0);
    const auto near = hitchesWhere(in, [](const HitchContext& h) { return h.cacheWriteBytes && *h.cacheWriteBytes > 0; });
    const bool nearRepeated = static_cast<std::int64_t>(near.size()) >= c.minRepeatedHitches;
    if (grown < c.shaderCacheGrowthBytes && written < c.shaderCacheGrowthBytes && !nearRepeated)
        return notTriggered(std::move(r), "The driver's shader caches did not grow by " + fmt(c.shaderCacheGrowthBytes / 1048576.0, 0) +
                                              " MiB or more during the recording.");
    if (static_cast<std::int64_t>(in.hitches.size()) < c.minRepeatedHitches)
        return notTriggered(std::move(r), "The shader caches grew, but no repeated hitches were found.");
    r.state = RuleState::Triggered;
    r.classification = "shader_compilation_possible";
    r.severity = Severity::Info;
    r.confidence = Confidence::Possible;
    r.startNs = in.hitches.front().startNs;
    r.endNs = in.hitches.back().endNs;
    if (s.shaderCacheBytesGrown)
        r.evidence.push_back(RuleEvidence{"shader_cache_growth", "end minus start", grown, "bytes", "win32", "system", *r.startNs, *r.endNs, true});
    if (s.gameCacheWriteBytes)
        r.evidence.push_back(RuleEvidence{"game_shader_cache_writes", "sum", written, "bytes", "etw", "process", *r.startNs, *r.endNs, true});
    r.evidence.push_back(RuleEvidence{"hitch_count", "count", static_cast<double>(in.hitches.size()), "count", "presentmon", "process",
                                      *r.startNs, *r.endNs, true});
    for (const auto* h : near)
        r.evidence.push_back(RuleEvidence{"game_shader_cache_write_near_hitch", "sum", *h->cacheWriteBytes, "bytes", "etw", "process",
                                          h->startNs, h->endNs, true});
    r.alternatives = {"Another program using the graphics card wrote to the same caches.", "Loading new assets.", "Game logic."};
    r.limitations = {near.empty() ? "Cache growth is not tied to a time, so it cannot be matched to single hitches."
                                  : "A cache write close to a hitch is not proof that compiling a shader caused it.",
                     "A game can compile shaders without the driver cache growing."};
    r.retest = "Play the same route again straight away; compilation stalls should not repeat.";
    r.mitigation = "If the stalls only happen the first time, no hardware change is indicated.";
    r.plain = "The graphics driver stored new compiled shaders while there were repeated hitches, so some may come from compiling them.";
    r.technical = "Driver shader cache growth above the threshold together with repeated hitches.";
    if (nearRepeated) {
        r.plain = "Compiled shaders were written to the driver's cache right around several hitches, so those may come from compiling them.";
        r.technical = "The game wrote to a driver shader cache within 100 ms of " + std::to_string(near.size()) + " of " +
                      std::to_string(in.hitches.size()) + " hitches.";
    }
    return r;
}

RuleOutcome d09(const RuleInputs& in) {
    auto r = start("D09", "Private memory growth");
    const auto& c = in.config;
    std::vector<const WindowFeatures*> w;
    for (const auto& x : in.windows)
        if (x.privateBytes) w.push_back(&x);
    if (in.session.activeSeconds < c.minSessionSecondsRetention || w.size() < 8)
        return notEvaluable(std::move(r), "Needs at least " + fmt(c.minSessionSecondsRetention, 0) + " s of recording with process memory readings.");
    constexpr std::size_t kPhases = 4;
    std::vector<double> phase;
    for (std::size_t p = 0; p < kPhases; ++p) {
        std::vector<double> v;
        for (std::size_t i = p * w.size() / kPhases; i < (p + 1) * w.size() / kPhases; ++i) v.push_back(*w[i]->privateBytes);
        phase.push_back(medianOf(std::move(v)));
    }
    bool rising = true;
    for (std::size_t p = 1; p < kPhases; ++p) rising = rising && phase[p] > phase[p - 1];
    const double growth = phase.back() - phase.front();
    const double need = std::max(c.retentionMinBytes, c.retentionMinGrowthRatio * phase.front());
    const double meanStep = growth / static_cast<double>(kPhases - 1);
    if (!rising || growth < need || phase[kPhases - 1] - phase[kPhases - 2] < c.retentionPlateauRatio * meanStep)
        return notTriggered(std::move(r), "Private memory did not grow steadily by at least " + fmt(need / 1048576.0, 0) + " MiB without levelling off.");
    r.state = RuleState::Triggered;
    r.classification = "memory_growth";
    r.confidence = Confidence::Possible;
    r.coverage = 1.0;
    r.startNs = w.front()->startNs;
    r.endNs = w.back()->endNs;
    for (std::size_t p = 0; p < kPhases; ++p)
        r.evidence.push_back(RuleEvidence{"private_bytes_phase_" + std::to_string(p + 1), "median", phase[p], "bytes", "win32", "process",
                                          w[p * w.size() / kPhases]->startNs, w[(p + 1) * w.size() / kPhases - 1]->endNs, true});
    r.alternatives = {"Caching or streaming of new areas.", "Resources the game keeps on purpose."};
    r.limitations = {"The phases were not verified to be the same route, and allocations are not traced; this is not evidence of a leak."};
    if (const auto rate = in.session.allocationsPerSecond) {
        r.evidence.push_back(RuleEvidence{"memory_requests_per_second", "mean over the trace", *rate, "1/s", "etw", "process",
                                          *r.startNs, *r.endNs, true});
        r.limitations = {"The phases were not verified to be the same route, and memory requests are counted, not followed to what they were for; "
                         "this is not evidence of a leak."};
    }
    r.retest = "Repeat the same loop several times in one recording and compare the loops.";
    r.mitigation = "If growth continues across identical loops, restarting the game clears it.";
    r.plain = "The game's private memory kept rising through the recording.";
    r.technical = "Median private bytes rose in each of four consecutive phases.";
    return r;
}

RuleOutcome d10(const RuleInputs& in) {
    auto r = start("D10", "Thermal or power constraint");
    const auto& c = in.config;
    double maxClock = 0;
    std::vector<double> freeMs;
    // Peak clock and the comparison come from busy stretches only: an idle card in a menu or a loading screen reports no
    // limit, boosts differently and draws faster, which is not gameplay to compare against.
    const auto has = [&](const WindowFeatures& w) {
        return w.throttleShare && w.graphicsClockMhz && (!w.gpuUtilPercent || *w.gpuUtilPercent >= c.throttleBusyUtilPercent);
    };
    for (const auto& w : in.windows) {
        if (!w.evaluable || !has(w)) continue;
        maxClock = std::max(maxClock, *w.graphicsClockMhz);
        if (*w.throttleShare <= 0.0) freeMs.push_back(w.medianMs);
    }
    const auto hot = [](const WindowFeatures& w) { return w.hotShare.value_or(0.0) >= 0.5; };
    const auto reasoned = match(in, has, [](const WindowFeatures& w) { return *w.throttleShare >= 0.5; });
    if (reasoned.evaluable.empty()) return notEvaluable(std::move(r), "No busy window had both clock event reasons and clock readings.");
    if (static_cast<std::int64_t>(reasoned.hits.size()) < c.minRuleWindows)
        return notTriggered(std::move(r), "No sustained thermal, power or hardware slowdown reason was reported.");
    const bool anyHot = std::ranges::count_if(reasoned.hits, [&](const WindowFeatures* w) { return hot(*w); }) >= c.minRuleWindows;
    const std::string atLimit =
        "The graphics card was at its own power limit, which is normal under full load. No thermal or hardware slowdown was reported";
    if (freeMs.empty()) {
        if (!anyHot) return notTriggered(std::move(r), atLimit + ".");
        return notEvaluable(std::move(r), "A slowdown reason was reported throughout, so there are no unthrottled windows to compare against.");
    }
    const double freeMedian = medianOf(std::move(freeMs));
    Match m;
    m.evaluable = reasoned.evaluable;
    for (const auto* w : reasoned.hits)
        if (*w->graphicsClockMhz <= c.clockDropRatio * maxClock && w->medianMs >= c.throttleSlowdown * freeMedian) m.hits.push_back(w);
    if (static_cast<std::int64_t>(m.hits.size()) < c.minRuleWindows)
        return notTriggered(std::move(r), "Slowdown reasons were reported, but without both lower clocks and slower frames.");
    std::vector<const WindowFeatures*> overheated;
    for (const auto* w : m.hits)
        if (hot(*w)) overheated.push_back(w);
    const bool warn = static_cast<std::int64_t>(overheated.size()) >= c.minRuleWindows;
    if (warn) m.hits = std::move(overheated);
    m.fill(r);
    r.classification = warn ? "thermal_or_power_limit" : "power_limit";
    r.severity = warn ? Severity::Warning : Severity::Info;
    r.confidence = warn ? Confidence::Likely : Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.throttleShare; }, "samples_with_slowdown_reason", "ratio", "nvml", "device");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.graphicsClockMhz; }, "graphics_clock", "mhz", "nvml", "device");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return std::optional<double>(w.medianMs); }, "frame_time", "ms", "presentmon", "process");
    r.alternatives = {"Normal boost behavior in a different part of the game."};
    r.limitations = {"CPU thermal limits are not read."};
    if (warn) {
        r.retest = "Check cooling and power limits, then record the same scene again after the system has cooled.";
        r.mitigation = "Improve airflow or check the card's power setup. Ludoris never changes clocks or limits.";
        r.plain = "The graphics card reported a thermal or power slowdown while its clocks were lower and frames were slower.";
    } else {
        r.retest = "Record the same scene again to see whether these stretches repeat.";
        r.mitigation = "Nothing is wrong with cooling. Lower graphics settings if those stretches feel slow.";
        r.plain = "In some stretches the graphics card was held at its power limit and drew frames more slowly. That is normal when a scene is heavy; it is not a cooling problem.";
    }
    r.technical = "Clock event reasons, clock drop and slower frames coincided in " + std::to_string(m.hits.size()) + " windows.";
    return r;
}

RuleOutcome d11(const RuleInputs& in) {
    auto r = start("D11", "Frame cap or VSync");
    const auto& c = in.config;
    if (!in.session.hasFrames || !anyEvaluable(in)) return notEvaluable(std::move(r), kNoWindows);
    const auto m = match(in, [](const WindowFeatures& w) { return w.configuredCapShare || w.pacingShare; },
                         [&](const WindowFeatures& w) { return windowIsCapped(w, c); });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No window could be compared against a cap period.");
    if (!m.enough(c)) return notTriggered(std::move(r), "Frame intervals did not cluster at a cap with GPU headroom.");
    m.fill(r);
    const bool configured = in.session.capFps.has_value();
    r.classification = configured ? "capped" : "possible_cap";
    r.confidence = configured ? Confidence::Observed : Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.configuredCapShare ? w.configuredCapShare : w.pacingShare; }, "intervals_at_the_cap_period", "ratio", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.gpuBusyRatio; }, "gpu_busy_share_of_frame_time", "ratio", "presentmon", "process");
    if (!configured) addMedian(r, m.hits, [](const WindowFeatures& w) { return w.pacingRateFps; }, "matching_frame_rate", "fps", "presentmon", "process");
    r.alternatives = {"A steady scene that happens to run at this rate."};
    r.limitations = {"Capped periods are excluded from the GPU and CPU limit checks."};
    // Pacing that matches the screen (or a whole fraction of it) points at the screen or VSync, not a cap in the game.
    bool atScreenRate = false;
    if (!configured && in.session.displayRefreshHz) {
        std::vector<double> rates;
        for (const auto* w : m.hits)
            if (w->pacingRateFps) rates.push_back(*w->pacingRateFps);
        const double rate = medianOf(std::move(rates));
        for (int divisor = 1; divisor <= 4 && rate > 0; ++divisor)
            if (std::fabs(rate - *in.session.displayRefreshHz / divisor) <= c.capTolerance * rate) atScreenRate = true;
        if (atScreenRate) r.evidence.push_back(RuleEvidence{"display_refresh", "during the recording", *in.session.displayRefreshHz, "hz",
                                                            "win32", "system", *r.startNs, *r.endNs, true});
    }
    if (!configured) r.limitations.push_back("No cap was declared; this is inferred from even frame pacing only.");
    r.retest = "Turn off the frame limiter and VSync, or enter the cap in the test conditions, and record again.";
    r.mitigation = "If you want a higher frame rate, raise or remove the cap; otherwise it is working as intended.";
    r.plain = configured ? "The game ran at the frame cap you declared, with graphics headroom to spare."
                         : "Frame times were very even at one frame rate while the graphics card had headroom, which suggests a frame limiter.";
    if (atScreenRate) {
        r.classification = "display_limit";
        r.plain = "Frames were paced at the screen's refresh rate or a fraction of it, which points at VSync or the screen rather "
                  "than a cap inside the game.";
    }
    r.technical = "Clustering within +/-" + fmt(100 * c.capTolerance, 0) + "% in " + std::to_string(m.hits.size()) + " windows.";
    return r;
}

RuleOutcome d12(const RuleInputs& in) {
    auto r = start("D12", "Background or collection interference");
    const auto& c = in.config;
    const auto competing = [&](const WindowFeatures& w) {
        return (w.otherGpuPercent && *w.otherGpuPercent >= c.otherGpuPercent) || (w.otherCpuPercent && *w.otherCpuPercent >= c.otherCpuPercent);
    };
    const auto m = match(in, [](const WindowFeatures& w) { return w.otherGpuPercent || w.otherCpuPercent; },
                         [&](const WindowFeatures& w) { return competing(w); });
    const bool lossy = in.session.lossShare && *in.session.lossShare > c.lossShare;
    if (m.evaluable.empty() && !in.session.lossShare) return notEvaluable(std::move(r), "No background-load or collection-loss data was available.");
    if (static_cast<std::int64_t>(m.hits.size()) < c.minRuleWindows && !lossy)
        return notTriggered(std::move(r), "No sustained competing load or notable frame loss.");
    m.fill(r);
    r.classification = "interference";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Possible;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.otherGpuPercent; }, "gpu_use_outside_the_game", "percent", "nvml", "device");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.otherCpuPercent; }, "cpu_use_outside_the_game", "percent", "win32", "system");
    if (lossy) r.evidence.push_back(RuleEvidence{"frames_lost_share", "share", *in.session.lossShare, "ratio", "presentmon", "system", 0, 0, true});
    r.alternatives = {"Helper processes of the game itself."};
    r.limitations = {"Other programs are not identified; only their combined load is measured."};
    r.retest = "Close programs you choose and record the same scene again.";
    r.mitigation = "Close heavy background programs before playing.";
    r.plain = lossy && m.hits.empty() ? "Some frame records were lost during collection, so the results are less reliable."
                                      : "Something other than the game was using a large share of the system while recording.";
    r.technical = "Load outside the target process, or frame loss, above the thresholds.";
    return r;
}

RuleOutcome d13(const RuleInputs& in) {
    auto r = start("D13", "The screen shows fewer frames than the game draws");
    const auto& c = in.config;
    const auto& s = in.session;
    if (!s.hasFrames || !anyEvaluable(in)) return notEvaluable(std::move(r), kNoWindows);
    // Generated frames are counted among the drawn ones, which would make the comparison meaningless.
    if (s.frameGenerationOn || s.generatedFramesPresent)
        return notEvaluable(std::move(r), "Frame generation was on, so frames drawn and frames shown are not comparable.");
    const auto m = match(in, [](const WindowFeatures& w) { return w.drawnFps && w.shownFps; },
                         [&](const WindowFeatures& w) {
                             return *w.shownFps < c.shownRatioLow * *w.drawnFps && w.shownClusterShare &&
                                    *w.shownClusterShare >= c.capClusterShare;
                         });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "No window had frames reaching the screen.");
    if (!m.enough(c)) return notTriggered(std::move(r), "Most frames drawn reached the screen.");
    m.fill(r);
    r.classification = "frames_not_shown";
    r.severity = Severity::Warning;
    r.confidence = Confidence::Observed;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.drawnFps; }, "frames_drawn_per_second", "fps", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.shownFps; }, "frames_shown_per_second", "fps", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.shownClusterFps; }, "shown_rate_cluster", "fps", "presentmon", "process");
    if (s.displayRefreshHz)
        r.evidence.push_back(RuleEvidence{"display_refresh", "during the recording", *s.displayRefreshHz, "hz", "win32", "system",
                                          *r.startNs, *r.endNs, true});
    r.alternatives = {"A capture or overlay program changing how frames are shown.", "A screen running below its maximum rate.",
                      "Frame generation that was not declared."};
    r.limitations = {"How the frames are presented is estimated from Windows' presentation records."};
    if (!s.windowModeText.empty()) r.limitations.push_back("The game appears to have run " + s.windowModeText + ".");
    if (s.vsyncOn) r.limitations.push_back(std::string("VSync appears to have been ") + (*s.vsyncOn ? "on." : "off."));
    r.retest = "Check the refresh rate and VSync settings in the game, change only one, and record again.";
    r.mitigation = "Check the refresh rate set in the game, VSync and the window mode.";
    r.plain = "The game drew more frames than the screen showed, so the extra frames are not seen in full. A refresh rate set in "
              "the game, VSync or the window mode usually causes this.";
    r.technical = "Frames shown below " + fmt(c.shownRatioLow, 2) + " of frames drawn, clustered at one rate, in " +
                  std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " windows.";
    return r;
}

RuleOutcome d14(const RuleInputs& in) {
    auto r = start("D14", "Frame rate fell during the recording");
    const auto& c = in.config;
    std::vector<const WindowFeatures*> w;
    for (const auto& x : in.windows)
        if (x.evaluable && x.medianMs > 0) w.push_back(&x);
    constexpr std::size_t kPhases = 4;
    if (in.session.activeSeconds < c.minDeclineSeconds || w.size() < 2 * kPhases)
        return notEvaluable(std::move(r), "Needs at least " + fmt(c.minDeclineSeconds, 0) + " s of recording in " +
                                              std::to_string(2 * kPhases) + " or more windows.");
    const auto first = [&](std::size_t p) { return p * w.size() / kPhases; };
    const auto medianIn = [&](std::size_t p, const std::function<std::optional<double>(const WindowFeatures&)>& get) {
        std::vector<double> v;
        for (std::size_t i = first(p); i < first(p + 1); ++i)
            if (const auto x = get(*w[i])) v.push_back(*x);
        return v.empty() ? std::optional<double>() : std::optional<double>(medianOf(std::move(v)));
    };
    std::array<double, kPhases> ms{};
    for (std::size_t p = 0; p < kPhases; ++p) ms[p] = *medianIn(p, [](const WindowFeatures& x) { return std::optional<double>(x.medianMs); });
    const double rise = ms.back() / ms.front() - 1.0;
    // Once it has risen, a later phase that returns to half the rise or less counts as a recovery.
    bool recovered = false, risen = false;
    for (std::size_t p = 1; p < kPhases; ++p) {
        if (ms[p] >= ms[0] * (1.0 + c.declineRatio)) risen = true;
        else if (risen && ms[p] <= ms[0] * (1.0 + c.declineRatio / 2)) recovered = true;
    }
    if (rise <= c.declineRatio || recovered)
        return notTriggered(std::move(r), "Average frame time did not rise by more than " + fmt(100 * c.declineRatio, 0) +
                                              " % between the first and last quarter without recovering.");
    r.state = RuleState::Triggered;
    r.classification = "frame_rate_fell";
    r.severity = Severity::Notice;
    r.confidence = Confidence::Observed;
    r.coverage = 1.0;
    r.startNs = w.front()->startNs;
    r.endNs = w.back()->endNs;
    for (std::size_t p = 0; p < kPhases; ++p) {
        const std::int64_t a = w[first(p)]->startNs, b = w[first(p + 1) - 1]->endNs;
        const std::string n = std::to_string(p + 1);
        r.evidence.push_back(RuleEvidence{"frame_rate_phase_" + n, "median", 1000.0 / ms[p], "fps", "presentmon", "process", a, b, true});
        if (const auto v = medianIn(p, [](const WindowFeatures& x) { return x.busiestThreadCores; }))
            r.evidence.push_back(RuleEvidence{"busiest_thread_phase_" + n, "median", *v, "cores", "win32", "thread", a, b, true});
        if (const auto v = medianIn(p, [](const WindowFeatures& x) { return x.privateBytes; }))
            r.evidence.push_back(RuleEvidence{"private_bytes_phase_" + n, "median", *v, "bytes", "win32", "process", a, b, true});
        if (const auto v = medianIn(p, [](const WindowFeatures& x) { return x.graphicsClockMhz; }))
            r.evidence.push_back(RuleEvidence{"graphics_clock_phase_" + n, "median", *v, "mhz", "nvml", "device", a, b, true});
    }
    r.alternatives = {"More happening on screen as play goes on.", "Memory growing.", "Heat."};
    r.limitations = {"The phases are not the same content, so a change in the game can look like a decline."};
    r.retest = "Repeat the same replay or route and compare the phases again.";
    r.mitigation = "If the same content slows down only after a while, restarting the game shows whether it is the game.";
    r.plain = "The frame rate fell as the recording went on and did not recover.";
    r.technical = "Median frame time rose " + fmt(100 * rise, 0) + " % from the first to the last of four phases.";
    return r;
}

RuleOutcome d15(const RuleInputs& in) {
    auto r = start("D15", "Other programs' code runs inside the game");
    if (!in.session.modulesSeen)
        return notEvaluable(std::move(r), "Which libraries the game loaded needs a detailed run (Ludoris started as administrator).");
    if (in.session.overlayModules.empty())
        return notTriggered(std::move(r), "No known overlay or capture library was loaded into the game.");
    r.state = RuleState::Triggered;
    r.classification = "foreign_code";
    r.severity = Severity::Info;
    r.confidence = Confidence::Observed;
    r.coverage = 1.0;
    r.startNs = in.windows.empty() ? 0 : in.windows.front().startNs;
    r.endNs = in.windows.empty() ? 0 : in.windows.back().endNs;
    std::string names;
    for (const auto& name : in.session.overlayModules) {
        names += (names.empty() ? "" : ", ") + name;
        r.evidence.push_back(RuleEvidence{"library_loaded:" + name, "seen", 1, "count", "etw", "process", *r.startNs, *r.endNs, true});
    }
    if (in.session.overlayCpuShare)
        r.evidence.push_back(RuleEvidence{"other_code_cpu_share", "share of processor samples", *in.session.overlayCpuShare, "ratio",
                                          "etw", "process", *r.startNs, *r.endNs, true});
    r.alternatives = {"The overlay is part of the game's own launcher."};
    r.limitations = {"Being loaded does not show that it changed the frame rate."};
    r.retest = "Close one overlay or capture program you choose and record the same scene again.";
    r.mitigation = "If the retest is better, leave that program closed while playing.";
    r.plain = "Code from other programs was running inside the game: " + names + ".";
    r.technical = "Overlay or capture libraries among the game's loaded images.";
    return r;
}

}  // namespace

RuleOutcome d16(const RuleInputs& in) {
    auto r = start("D16", "Frame generation");
    const auto& c = in.config;
    if (!in.session.hasFrames || !anyEvaluable(in)) return notEvaluable(std::move(r), kNoWindows);
    const auto m = match(in, [](const WindowFeatures& w) { return w.gpuBusyRatio && w.cpuBusyRatio; },
                         [](const WindowFeatures& w) { return w.generatedShare.has_value(); });
    if (m.evaluable.empty()) return notEvaluable(std::move(r), "The frames' processor and graphics times were not recorded.");
    if (!m.enough(c))
        return notTriggered(std::move(r), "Near-empty frames between rendered ones were seen in " + std::to_string(m.hits.size()) + " of " +
                                              std::to_string(m.evaluable.size()) + " windows.");
    m.fill(r);
    r.classification = "frame_generation";
    r.severity = Severity::Info;
    r.confidence = Confidence::Likely;
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.generatedShare; }, "generated_share_of_frames", "ratio", "presentmon", "process");
    addMedian(r, m.hits, [](const WindowFeatures& w) { return w.renderedFps; }, "rendered_frame_rate", "fps", "presentmon", "process");
    std::vector<double> shares, rates;
    for (const auto* w : m.hits) {
        shares.push_back(*w->generatedShare);
        rates.push_back(*w->renderedFps);
    }
    r.alternatives = {"A game that hands over two frames for each one it renders."};
    r.limitations = {"PresentMon does not mark generated frames here; this is read from each frame's processor and graphics times."};
    r.retest = "Turn frame generation off and record the same scene.";
    r.plain = "Frame generation was on: about " + fmt(100.0 * medianOf(std::move(shares)), 0) +
              "% of the frames counted were generated between rendered ones. The game itself rendered about " +
              fmt(medianOf(std::move(rates)), 0) +
              " frames a second and responds to input at that rate; the frame rates here include the generated frames.";
    r.technical = "Presents with almost no processor or graphics time alternated with rendered frames in " +
                  std::to_string(m.hits.size()) + " of " + std::to_string(m.evaluable.size()) + " windows.";
    return r;
}

std::vector<RuleOutcome> evaluateRules(const RuleInputs& in) {
    return {d01(in), d02(in), d03(in), d04(in), d05(in), d06(in), d07(in), d08(in),
            d09(in), d10(in), d11(in), d12(in), d13(in), d14(in), d15(in), d16(in)};
}

Limit limitOf(const WindowFeatures& w, const RulesConfig& c) {
    if (windowIsCapped(w, c)) return Limit::Cap;
    if (w.gpuBusyRatio && w.gpuUtilPercent && *w.gpuBusyRatio >= c.gpuBusyRatioHigh && *w.gpuUtilPercent >= c.gpuUtilHighPercent)
        return Limit::Gpu;
    if (w.gpuBusyRatio && *w.gpuBusyRatio <= c.gpuBusyRatioLow &&
        ((w.cpuBusyRatio && *w.cpuBusyRatio >= c.cpuBusyRatioHigh) || (w.busiestThreadCores && *w.busiestThreadCores >= c.hotThreadCores)))
        return Limit::Cpu;
    return Limit::None;
}

std::string sessionClass(const std::vector<WindowFeatures>& windows, const RulesConfig& c) {
    std::int64_t evaluable = 0, gpu = 0, cpu = 0, capped = 0;
    for (const auto& w : windows) {
        if (!w.evaluable) continue;
        ++evaluable;
        switch (limitOf(w, c)) {
            case Limit::Cap: ++capped; break;
            case Limit::Gpu: ++gpu; break;
            case Limit::Cpu: ++cpu; break;
            case Limit::None: break;
        }
    }
    if (evaluable == 0) return "unavailable";
    const double need = c.sessionAgreement * static_cast<double>(evaluable);
    if (static_cast<double>(capped) >= need) return "capped";
    if (static_cast<double>(gpu) >= need) return "gpu_limited";
    if (static_cast<double>(cpu) >= need) return "cpu_side";
    if (gpu > 0 && cpu > 0) return "mixed";
    return "inconclusive";
}

}  // namespace ludoris::analysis
