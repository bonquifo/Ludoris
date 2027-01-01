#include "window_features.h"

#include "../metrics/stat_util.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ludoris::analysis {

namespace {

// Frame rates a limiter is commonly set to; used only to name a measured rate.
constexpr std::array<double, 12> kCommonRates = {30, 60, 72, 75, 90, 100, 120, 144, 165, 180, 240, 360};
// Clock event reason bits that mean a power, thermal or hardware slowdown (NVML nvmlClocksEventReason*):
// SwPowerCap 0x4, HwSlowdown 0x8, SwThermal 0x20, HwThermal 0x40, HwPowerBrake 0x80.
constexpr std::uint64_t kThrottleMask = 0x4 | 0x8 | 0x20 | 0x40 | 0x80;
// The same without SwPowerCap, which a card at full load reports all the time.
constexpr std::uint64_t kHotMask = kThrottleMask & ~std::uint64_t{0x4};
constexpr std::int64_t kHitchNeighbourhoodNs = 100'000'000;

std::optional<double> median(std::vector<double>& v) {
    if (v.empty()) return std::nullopt;
    return medianInPlace(v);
}

bool startsWith(const std::string& s, const std::string& prefix) { return s.rfind(prefix, 0) == 0; }
bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

struct Channels {
    const SensorChannel *gpuUtil = nullptr, *gpuMemUsed = nullptr, *gpuClock = nullptr, *gpuReasons = nullptr;
    const SensorChannel *systemCpu = nullptr, *processCpuShare = nullptr, *processCores = nullptr;
    const SensorChannel *available = nullptr, *commit = nullptr, *commitLimit = nullptr, *privateBytes = nullptr;
    const SensorChannel *processVram = nullptr, *etwHardFaults = nullptr, *etwReady = nullptr, *etwDiskLatency = nullptr;
    const SensorChannel* busiestThread = nullptr;   // the 1 Hz sampler's figure
    const SensorChannel *etwPaged = nullptr, *etwCacheWrites = nullptr;
    std::vector<const SensorChannel*> gameEngines, diskLatency, etwThreadCpu, etwIoBytes;
};

Channels pick(const std::vector<SensorChannel>& all, const std::string& adapterKey, const std::string& luid) {
    Channels c;
    for (const auto& ch : all) {
        const auto& m = ch.metric;
        if (ch.entityId == adapterKey && startsWith(m, "gpu.")) {
            if (endsWith(m, ".utilization_percent")) c.gpuUtil = &ch;
            else if (endsWith(m, ".memory_used_bytes")) c.gpuMemUsed = &ch;
            else if (endsWith(m, ".clock_graphics_mhz")) c.gpuClock = &ch;
            else if (endsWith(m, ".clock_event_reasons")) c.gpuReasons = &ch;
        }
        if (!luid.empty() && startsWith(m, "gpu.process.engine." + luid + ".") &&
            (endsWith(m, ".3d.percent") || m.find(".compute") != std::string::npos))
            c.gameEngines.push_back(&ch);
        if (!luid.empty() && m == "gpu.process.memory_dedicated_bytes." + luid) c.processVram = &ch;
        if (m == "cpu.system.percent") c.systemCpu = &ch;
        else if (m == "cpu.process.percent_of_system") c.processCpuShare = &ch;
        else if (m == "cpu.process.cores") c.processCores = &ch;
        else if (m == "memory.system.available_bytes") c.available = &ch;
        else if (m == "memory.system.commit_bytes") c.commit = &ch;
        else if (m == "memory.system.commit_limit_bytes") c.commitLimit = &ch;
        else if (m == "memory.process.private_bytes") c.privateBytes = &ch;
        else if (startsWith(m, "disk.") && endsWith(m, ".avg_read_latency_ms")) c.diskLatency.push_back(&ch);
        else if (m == "cpu.process.busiest_thread_cores") c.busiestThread = &ch;
        else if (m == "etw.thread.cpu_ms") c.etwThreadCpu.push_back(&ch);
        else if (m == "etw.process.hard_faults") c.etwHardFaults = &ch;
        else if (m == "etw.process.gpu_paged_bytes") c.etwPaged = &ch;
        else if (m == "etw.process.shader_cache_write_bytes") c.etwCacheWrites = &ch;
        else if (m == "etw.process.ready_ms") c.etwReady = &ch;
        else if (m == "etw.process.disk_read_latency_ms") c.etwDiskLatency = &ch;
        else if (m == "etw.process.disk_read_bytes" || m == "etw.process.file_read_bytes") c.etwIoBytes.push_back(&ch);
    }
    return c;
}

bool hasOk(const SensorChannel* c) {
    return c && std::any_of(c->points.begin(), c->points.end(), [](const SensorPoint& p) { return p.value.has_value(); });
}

std::optional<double> p50(const SensorChannel* c, std::int64_t a, std::int64_t b) {
    if (!c) return std::nullopt;
    return channelStats(*c, a, b).p50;
}

// The game's own 3D+compute engine share in the window: the sum of the median of each engine channel.
std::optional<double> engineShare(const Channels& c, std::int64_t a, std::int64_t b) {
    std::optional<double> total;
    for (const auto* e : c.gameEngines)
        if (const auto v = p50(e, a, b)) total = total.value_or(0.0) + *v;
    return total;
}

void attachSensors(WindowFeatures& w, const Channels& c, const WindowInputs& in) {
    const auto a = w.startNs, b = w.endNs;
    w.gpuUtilPercent = p50(c.gpuUtil, a, b);
    if (const auto own = engineShare(c, a, b); own && w.gpuUtilPercent) w.otherGpuPercent = std::max(0.0, *w.gpuUtilPercent - *own);
    w.processCores = p50(c.processCores, a, b);
    const auto system = p50(c.systemCpu, a, b);
    const auto own = p50(c.processCpuShare, a, b);
    if (system && own) w.otherCpuPercent = std::max(0.0, *system - *own);
    if (const auto avail = p50(c.available, a, b); avail && in.physicalRamBytes && *in.physicalRamBytes > 0)
        w.availableRamRatio = *avail / *in.physicalRamBytes;
    const auto commit = p50(c.commit, a, b);
    const auto limit = p50(c.commitLimit, a, b);
    if (commit && limit && *limit > 0) w.commitRatio = *commit / *limit;
    if (c.etwHardFaults) w.hardFaults = channelSum(*c.etwHardFaults, a, b);
    if (c.etwPaged) w.pagedBytes = channelSum(*c.etwPaged, a, b);
    w.privateBytes = p50(c.privateBytes, a, b);
    w.processVramBytes = p50(c.processVram, a, b);
    w.deviceVramBytes = p50(c.gpuMemUsed, a, b);
    w.graphicsClockMhz = p50(c.gpuClock, a, b);
    if (c.gpuReasons) {
        std::int64_t n = 0, throttled = 0, hot = 0;
        for (const auto& p : c.gpuReasons->points) {
            const std::int64_t mid = p.startNs + (p.endNs - p.startNs) / 2;
            if (!p.value || mid < a || mid >= b) continue;
            ++n;
            const auto reasons = static_cast<std::uint64_t>(*p.value);
            if ((reasons & kThrottleMask) != 0) ++throttled;
            if ((reasons & kHotMask) != 0) ++hot;
        }
        if (n > 0) {
            w.throttleShare = static_cast<double>(throttled) / static_cast<double>(n);
            w.hotShare = static_cast<double>(hot) / static_cast<double>(n);
        }
    }
    for (const auto* d : c.diskLatency)
        if (const auto s = channelStats(*d, a, b).mean) w.diskLatencyMs = std::max(w.diskLatencyMs.value_or(0.0), *s);
    // Busiest thread: CPU time of one thread within the window, in cores. Bins with no run time have no row.
    for (const auto* t : c.etwThreadCpu)
        if (const auto sum = channelSum(*t, a, b)) {
            const double cores = *sum / (static_cast<double>(b - a) / 1e6);
            w.busiestThreadCores = std::max(w.busiestThreadCores.value_or(0.0), cores);
        }
    // Without the kernel trace, the busiest thread of each sampled second stands in for it.
    if (c.etwThreadCpu.empty() && c.busiestThread) w.busiestThreadCores = channelStats(*c.busiestThread, a, b).mean;
}

std::optional<double> shareNear(const std::vector<double>& durations, double periodMs, double tolerance) {
    if (durations.empty() || periodMs <= 0) return std::nullopt;
    const auto n = std::count_if(durations.begin(), durations.end(),
                                 [&](double d) { return std::fabs(d - periodMs) <= tolerance * periodMs; });
    return static_cast<double>(n) / static_cast<double>(durations.size());
}

// Frame generation puts a frame made from two others between the ones the game renders. PresentMon does not say which
// those are (that needs support inside the game), but they cost next to no processor or graphics time, while the
// rendered frames around them cost a whole frame's worth. A run of presents is taken to have generated frames when
// between a third and four fifths of them are such near-empty ones (2x to 4x generation).
constexpr double kEmptyBelowTypical = 0.2;   // of the run's 75th percentile
constexpr double kTypicalAtLeastMs = 1.0;
constexpr double kGeneratedLeast = 0.35, kGeneratedMost = 0.8;

std::vector<bool> generatedPresents(const std::vector<Present>& presents) {
    std::vector<bool> out(presents.size(), false);
    std::vector<double> cpu, gpu;
    for (const auto& p : presents)
        if (p.cpu && p.gpu) {
            cpu.push_back(*p.cpu);
            gpu.push_back(*p.gpu);
        }
    if (cpu.empty() || cpu.size() * 10 < presents.size() * 9) return out;
    const auto upper = [](std::vector<double>& v) {
        const auto at = v.begin() + static_cast<std::ptrdiff_t>(v.size() * 3 / 4);
        std::nth_element(v.begin(), at, v.end());
        return *at;
    };
    const double typicalCpu = upper(cpu), typicalGpu = upper(gpu);
    if (typicalCpu < kTypicalAtLeastMs || typicalGpu < kTypicalAtLeastMs) return out;
    std::size_t found = 0;
    for (std::size_t i = 0; i < presents.size(); ++i) {
        const auto& p = presents[i];
        if (p.cpu && p.gpu && *p.cpu < kEmptyBelowTypical * typicalCpu && *p.gpu < kEmptyBelowTypical * typicalGpu) {
            out[i] = true;
            ++found;
        }
    }
    const double share = static_cast<double>(found) / static_cast<double>(presents.size());
    if (share < kGeneratedLeast || share > kGeneratedMost) out.assign(presents.size(), false);
    return out;
}

}  // namespace

std::vector<Present> renderedFrames(const std::vector<Present>& presents) {
    const auto generated = generatedPresents(presents);
    std::vector<Present> out;
    out.reserve(presents.size());
    Present sum{0, 0.0, 0.0};
    for (std::size_t i = 0; i < presents.size(); ++i) {
        const auto& p = presents[i];
        sum.ms += p.ms;
        sum.cpu = sum.cpu && p.cpu ? std::optional<double>(*sum.cpu + *p.cpu) : std::nullopt;
        sum.gpu = sum.gpu && p.gpu ? std::optional<double>(*sum.gpu + *p.gpu) : std::nullopt;
        if (generated[i]) continue;
        out.push_back(sum);
        sum = {0, 0.0, 0.0};
    }
    return out;
}

double namedRate(double rate) {
    const double nearest = *std::min_element(kCommonRates.begin(), kCommonRates.end(),
                                             [&](double x, double y) { return std::fabs(x - rate) < std::fabs(y - rate); });
    return std::fabs(nearest - rate) <= 0.015 * nearest ? nearest : rate;
}

bool isCommonRate(double rate) { return std::find(kCommonRates.begin(), kCommonRates.end(), rate) != kCommonRates.end(); }

std::optional<FrameCluster> dominantCluster(const std::vector<double>& durationsMs, double tolerance) {
    if (durationsMs.empty() || tolerance <= 0) return std::nullopt;
    std::vector<double> sorted = durationsMs;
    std::sort(sorted.begin(), sorted.end());
    // The widest run of intervals that one centre period can cover: from the lowest it covers to the highest.
    const double spread = (1.0 + tolerance) / (1.0 - tolerance);
    std::size_t bestFrom = 0, bestCount = 0, from = 0;
    for (std::size_t to = 0; to < sorted.size(); ++to) {
        while (from < to && sorted[to] > sorted[from] * spread) ++from;
        if (to - from + 1 > bestCount) {
            bestCount = to - from + 1;
            bestFrom = from;
        }
    }
    const double centre = sorted[bestFrom + bestCount / 2];
    if (!(centre > 0)) return std::nullopt;
    const auto near = std::count_if(sorted.begin(), sorted.end(),
                                    [&](double d) { return std::fabs(d - centre) <= tolerance * centre; });
    return FrameCluster{namedRate(1000.0 / centre), static_cast<double>(near) / static_cast<double>(sorted.size())};
}

Result<WindowResult> buildWindows(const WindowInputs& in, const RulesConfig& config) {
    WindowResult out;
    LUDORIS_TRY(selection, selectFrames(in.series, in.selection));
    const auto channels = pick(in.channels, in.adapterKey, in.adapterLuid);
    out.detailedThreads = std::any_of(channels.etwThreadCpu.begin(), channels.etwThreadCpu.end(), hasOk);
    out.detailedIo = std::any_of(channels.etwIoBytes.begin(), channels.etwIoBytes.end(), hasOk);

    const auto& frames = in.series.frames();
    const auto busyOf = [&](const FrameRecord& f) -> FrameBusy {
        const auto it = in.busyBySeq.find(f.seq);
        return it == in.busyBySeq.end() ? FrameBusy{} : it->second;
    };

    const std::int64_t origin = selection.value().windowStartNs;
    // A selected segment may reach past the recording; windows never do, or their number would follow the request
    // instead of the data.
    std::int64_t recorded = origin;
    for (const auto& f : frames) recorded = std::max(recorded, f.elapsedNs);
    const std::int64_t end = std::min(selection.value().windowEndNs, recorded);
    const auto span = static_cast<std::int64_t>(config.windowSeconds * 1e9);
    if (span <= 0) return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The analysis window must be longer than zero.");

    std::vector<double> allRatios, allDurations;
    std::size_t at = 0, shownAt = 0;
    const auto& eligible = selection.value().eligible;
    for (std::int64_t index = 0, start = origin; start < end; ++index, start += span) {
        WindowFeatures w;
        w.index = index;
        w.startNs = start;
        w.endNs = start + span;
        std::vector<double> durations, gpu, cpu;
        std::vector<Present> presents;
        CompensatedSum total;
        for (; at < eligible.size() && frames[eligible[at]].elapsedNs <= w.endNs; ++at) {
            const auto& f = frames[eligible[at]];
            durations.push_back(f.durationMs);
            total.add(f.durationMs);
            const auto b = busyOf(f);
            presents.push_back({f.durationMs, b.cpuBusyMs, b.gpuBusyMs});
        }
        // Busy shares are per rendered frame: counted per present, the cheap generated ones would make the graphics card
        // look idle for half of the time.
        const auto rendered = renderedFrames(presents);
        std::vector<double> renderedMs, gpuMs, cpuMs;
        out.presents += static_cast<std::int64_t>(presents.size());
        for (const auto& r : rendered) {
            if (r.ms <= 0) continue;
            renderedMs.push_back(r.ms);
            if (r.gpu) gpuMs.push_back(*r.gpu);
            if (r.cpu) cpuMs.push_back(*r.cpu);
            out.rendered.push_back(r);
            if (r.gpu) {
                gpu.push_back(*r.gpu / r.ms);
                allRatios.push_back(gpu.back());
            }
            if (r.cpu) cpu.push_back(*r.cpu / r.ms);
        }
        if (rendered.size() < presents.size() && total.value() > 0) {
            w.generatedShare = 1.0 - static_cast<double>(rendered.size()) / static_cast<double>(presents.size());
            w.renderedFps = 1000.0 * static_cast<double>(rendered.size()) / total.value();
        }
        w.frames = static_cast<std::int64_t>(durations.size());
        w.coverage = std::min(1.0, total.value() * 1e6 / static_cast<double>(span));
        out.activeSeconds += total.value() / 1000.0;
        allDurations.insert(allDurations.end(), durations.begin(), durations.end());
        if (w.frames < config.minWindowFrames) w.notEvaluableReason = "fewer_than_" + std::to_string(config.minWindowFrames) + "_frames";
        else if (w.coverage < config.minWindowCoverage) w.notEvaluableReason = "insufficient_coverage";
        else w.evaluable = true;
        if (in.capFps) w.configuredCapShare = shareNear(durations, 1000.0 / *in.capFps, config.capTolerance);
        if (!durations.empty()) {
            auto copy = durations;
            w.medianMs = medianInPlace(copy);
            if (total.value() > 0) w.drawnFps = 1000.0 * static_cast<double>(durations.size()) / total.value();
            if (!in.capFps) {
                if (const auto cluster = dominantCluster(durations, config.capTolerance)) {
                    w.pacingShare = cluster->share;
                    w.pacingRateFps = cluster->rateFps;
                }
            }
        }
        if (in.shown) {
            const auto& shownFrames = in.shown->frames();
            std::vector<double> shownDurations;
            CompensatedSum shownTotal;
            while (shownAt < shownFrames.size() && shownFrames[shownAt].elapsedNs <= w.startNs) ++shownAt;
            for (; shownAt < shownFrames.size() && shownFrames[shownAt].elapsedNs <= w.endNs; ++shownAt) {
                shownDurations.push_back(shownFrames[shownAt].durationMs);
                shownTotal.add(shownFrames[shownAt].durationMs);
            }
            if (shownTotal.value() > 0) {
                w.shownFps = 1000.0 * static_cast<double>(shownDurations.size()) / shownTotal.value();
                if (const auto cluster = dominantCluster(shownDurations, config.capTolerance)) {
                    w.shownClusterShare = cluster->share;
                    w.shownClusterFps = cluster->rateFps;
                }
            }
        }
        // Busy shares need the signal on most frames of the window, otherwise they would describe a biased subset.
        if (!gpu.empty() && gpu.size() * 10 >= rendered.size() * 9) w.gpuBusyRatio = median(gpu);
        if (!cpu.empty() && cpu.size() * 10 >= rendered.size() * 9) w.cpuBusyRatio = median(cpu);
        w.seconds = total.value() / 1000.0;
        w.renderedMedianMs = median(renderedMs);
        if (!gpuMs.empty() && gpuMs.size() * 10 >= rendered.size() * 9) w.gpuBusyMs = median(gpuMs);
        if (!cpuMs.empty() && cpuMs.size() * 10 >= rendered.size() * 9) w.cpuBusyMs = median(cpuMs);
        attachSensors(w, channels, in);
        out.windows.push_back(std::move(w));
    }
    out.gpuBusyRatioMedian = median(allRatios);

    // Slow windows: over the target budget, above the session median, or containing a hitch.
    const auto sessionMedian = median(allDurations);
    for (auto& w : out.windows) {
        const bool overBudget = in.targetFps && w.medianMs > 1000.0 / *in.targetFps;
        const bool overMedian = sessionMedian && w.medianMs > config.slowWindowFactor * *sessionMedian;
        const bool hitched = std::any_of(in.hitches.begin(), in.hitches.end(),
                                         [&](const HitchEvent& h) { return h.peakNs > w.startNs && h.peakNs <= w.endNs; });
        const bool cpuBound = w.gpuBusyRatio && *w.gpuBusyRatio <= config.gpuBusyRatioLow;
        w.slow = overBudget || overMedian || hitched || cpuBound;
    }

    for (const auto& h : in.hitches) {
        HitchContext c;
        c.startNs = h.startNs;
        c.endNs = h.endNs;
        c.peakMs = h.peakMs;
        std::vector<double> ratios;
        for (const auto& e : h.evidence) {
            const auto it = in.busyBySeq.find(e.seq);
            if (it != in.busyBySeq.end() && it->second.gpuBusyMs && e.durationMs > 0) ratios.push_back(*it->second.gpuBusyMs / e.durationMs);
        }
        c.gpuBusyRatio = median(ratios);
        const std::int64_t a = h.startNs - kHitchNeighbourhoodNs, b = h.endNs + kHitchNeighbourhoodNs;
        for (const auto* io : channels.etwIoBytes)
            if (const auto v = channelSum(*io, a, b)) c.ioReadBytes = std::max(c.ioReadBytes.value_or(0.0), *v);
        if (channels.etwDiskLatency) c.ioLatencyMs = channelStats(*channels.etwDiskLatency, a, b).mean;
        if (channels.etwHardFaults) c.hardFaults = channelSum(*channels.etwHardFaults, a, b);
        if (channels.etwReady) c.waitMs = channelSum(*channels.etwReady, a, b);
        if (channels.etwCacheWrites) c.cacheWriteBytes = channelSum(*channels.etwCacheWrites, a, b);
        out.hitches.push_back(c);
    }
    return out;
}

}  // namespace ludoris::analysis
