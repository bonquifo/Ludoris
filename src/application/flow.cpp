#include "flow.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/observations.h"
#include "../analysis/sensors/sensor_series.h"
#include "../analysis/services/diagnostic_service.h"
#include "../analysis/services/session_service.h"
#include "../capture/sensors/sensor_metrics.h"
#include "../platform/text.h"
#include "../storage/repositories.h"
#include "format.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace ludoris::application {
namespace {

namespace sm = capture::sensor_metrics;

// PC Latency readings at or above this are not delays: a game that stops sending its markers (a menu, a loading screen)
// leaves PresentMon measuring from a marker many seconds old.
constexpr double kStalePcLatencyMs = 500.0;

using Intervals = std::vector<std::pair<double, double>>;

bool inside(const Intervals& intervals, double seconds) {
    for (const auto& [from, to] : intervals)
        if (seconds > from && seconds <= to) return true;
    return false;
}

double total(const Intervals& intervals) {
    double out = 0;
    for (const auto& [from, to] : intervals) out += std::max(0.0, to - from);
    return out;
}

Intervals merged(Intervals in) {
    std::sort(in.begin(), in.end());
    Intervals out;
    for (const auto& next : in) {
        if (next.second <= next.first) continue;
        if (!out.empty() && next.first <= out.back().second) out.back().second = std::max(out.back().second, next.second);
        else out.push_back(next);
    }
    return out;
}

struct Recording {
    storage::SessionRow session;
    std::optional<std::string> gameProgram;
    std::optional<HardwareSnapshot> snapshot;
    std::vector<analysis::SensorChannel> channels;
    analysis::FrameDetail frames;
    std::vector<double> shownSeconds;          // when each frame that reached the screen did
    bool hasShownStream = false;
    std::vector<std::pair<double, double>> pcLatency;  // when (s) and ms, from games that send PC Latency events
    std::vector<std::pair<double, bool>> hybrid;       // when (s) and whether the frame crossed graphics cards
    nlohmann::json findings = nlohmann::json::array();
    nlohmann::json evidence = nlohmann::json::array();
    analysis::Observations observed;
};

Result<Recording> loadRecording(storage::Store& store, const SessionId& id) {
    Recording out;
    {
        auto guard = store.lock();
        auto& db = guard.db();
        LUDORIS_TRY(session, storage::sessions::get(db, id));
        out.session = session.value();
        if (out.session.origin == SessionOrigin::Imported)
            return makeError(ErrorCode::InvalidState, Subsystem::Analysis, "An imported record holds only summary figures.");
        if (const auto game = storage::games::get(db, out.session.gameId)) out.gameProgram = game.value().profile.selectedPath;
        if (out.session.snapshotId)
            if (auto snapshot = storage::snapshots::get(db, *out.session.snapshotId)) out.snapshot = snapshot.value();
        LUDORIS_TRY(channels, analysis::loadSensorChannels(db, id));
        out.channels = std::move(channels.value());
        LUDORIS_TRY(st, db.prepare("SELECT f.elapsed_ns, f.display_result FROM frame_intervals f JOIN session_streams s ON s.sid = f.stream_sid "
                                   "WHERE s.session_id = ? AND s.domain = 'displayed' AND f.session_sid = (SELECT sid FROM sessions WHERE id = ?);"));
        st.value().bind(1, id.toString()).bind(2, id.toString());
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            out.hasShownStream = true;
            if (st.value().text(1) == "displayed") out.shownSeconds.push_back(static_cast<double>(st.value().i64(0)) / 1e9);
        }
        LUDORIS_TRY(extra, db.prepare("SELECT f.elapsed_ns, f.ms_pc_latency, f.hybrid_present FROM frame_intervals f "
                                      "JOIN session_streams s ON s.sid = f.stream_sid WHERE s.session_id = ? AND s.domain = 'app_frame' "
                                      "AND f.session_sid = (SELECT sid FROM sessions WHERE id = ?) "
                                      "AND (f.ms_pc_latency IS NOT NULL OR f.hybrid_present IS NOT NULL);"));
        extra.value().bind(1, id.toString()).bind(2, id.toString());
        for (;;) {
            LUDORIS_TRY(row, extra.value().step());
            if (!row.value()) break;
            const double at = static_cast<double>(extra.value().i64(0)) / 1e9;
            if (const auto ms = extra.value().optF64(1); ms && *ms < kStalePcLatencyMs) out.pcLatency.emplace_back(at, *ms);
            if (const auto crossed = extra.value().optF64(2)) out.hybrid.emplace_back(at, *crossed > 0.5);
        }
        LUDORIS_TRY(observed, analysis::loadObservations(db, id, std::nullopt));
        out.observed = std::move(observed.value());
    }
    analysis::SessionService sessions(store);
    LUDORIS_TRY(detail, sessions.frameDetail(id));
    out.frames = std::move(detail.value());
    if (!store.readOnly() && out.session.state == CaptureState::Completed) (void)analysis::ensureAnalyzed(store, id);
    analysis::DiagnosticService diagnostics(store);
    if (auto f = diagnostics.findings(id)) out.findings = std::move(f.value());
    if (auto e = diagnostics.evidence(id)) out.evidence = std::move(e.value());
    return out;
}

double recordingSeconds(const Recording& r) {
    double seconds = r.frames.durationSeconds;
    if (r.session.activeDurationNs) seconds = std::max(seconds, static_cast<double>(*r.session.activeDurationNs) / 1e9);
    return seconds;
}

// The one-second stretches holding the slowest 1 % of frames.
Intervals slowest(const Recording& r) {
    if (r.frames.frames.empty()) return {};
    std::vector<double> ms;
    for (const auto& f : r.frames.frames) ms.push_back(f.ms);
    const auto at = static_cast<std::size_t>(std::floor(0.99 * static_cast<double>(ms.size() - 1)));
    std::nth_element(ms.begin(), ms.begin() + static_cast<std::ptrdiff_t>(at), ms.end());
    const double limit = ms[at];
    Intervals out;
    for (const auto& f : r.frames.frames)
        if (f.ms >= limit) out.push_back({std::floor(f.seconds), std::floor(f.seconds) + 1});
    return merged(std::move(out));
}

const nlohmann::json* triggered(const Recording& r, const std::string& rule) {
    for (const auto& f : r.findings)
        if (f.is_object() && f.value("ruleId", "") == rule && f.value("state", "") == "triggered") return &f;
    return nullptr;
}

Intervals findingIntervals(const Recording& r, const std::string& rule) {
    Intervals out;
    const std::string method = ":" + rule + "@";
    for (const auto& e : r.evidence) {
        if (e.value("method", "").find(method) == std::string::npos || e.value("role", "") == "contradicting") continue;
        out.push_back({e.value("startNs", 0.0) / 1e9, e.value("endNs", 0.0) / 1e9});
    }
    if (out.empty())
        if (const auto* f = triggered(r, rule); f && f->contains("startNs") && (*f)["startNs"].is_number() && (*f)["endNs"].is_number())
            out.push_back({(*f)["startNs"].get<double>() / 1e9, (*f)["endNs"].get<double>() / 1e9});
    return merged(std::move(out));
}

// ---- values ----------------------------------------------------------------------------------------------------------------------

struct Stats {
    std::optional<double> average, p95, maximum;
};

Stats statsOf(std::vector<double> values) {
    Stats out;
    if (values.empty()) return out;
    double sum = 0;
    for (const double v : values) sum += v;
    std::sort(values.begin(), values.end());
    out.average = sum / static_cast<double>(values.size());
    out.p95 = values[static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size()))) - 1];
    out.maximum = values.back();
    return out;
}

const analysis::SensorChannel* channelById(const Recording& r, const std::string& metric) {
    for (const auto& c : r.channels)
        if (c.metric == metric) return &c;
    return nullptr;
}

// Readings whose sampling second falls inside the stretch.
std::vector<double> readings(const analysis::SensorChannel& c, const Intervals& intervals) {
    std::vector<double> out;
    for (const auto& p : c.points)
        if (p.value && inside(intervals, static_cast<double>(p.endNs) / 1e9)) out.push_back(*p.value);
    return out;
}

FlowValue value(const std::string& id, const std::string& label, const std::string& unit, const analysis::SensorChannel* channel,
                const Intervals& intervals, const std::string& note = {}, double scale = 1.0) {
    FlowValue out{id, label, unit, {}, {}, {}, MetricStatus::NotCollected, {}, note};
    if (!channel) {
        out.note = note.empty() ? "not recorded" : note + "; not recorded";
        return out;
    }
    out.source = channel->source;
    auto found = readings(*channel, intervals);
    if (found.empty()) {
        out.note = note.empty() ? "no reading in this stretch" : note + "; no reading in this stretch";
        return out;
    }
    for (double& v : found) v *= scale;
    const Stats s = statsOf(std::move(found));
    out.average = s.average;
    out.p95 = s.p95;
    out.maximum = s.maximum;
    out.status = MetricStatus::Ok;
    return out;
}

FlowValue fact(const std::string& id, const std::string& label, const std::string& unit, std::optional<double> number_,
               const std::string& source, const std::string& note = {}) {
    FlowValue out{id, label, unit, number_, {}, {}, number_ ? MetricStatus::Ok : MetricStatus::NotCollected, source, note};
    return out;
}

std::string adapterKey(const Recording& r) { return r.session.adapterKey.value_or(""); }

const GpuInfo* recordedGpu(const Recording& r) {
    if (!r.snapshot) return nullptr;
    for (const auto& g : r.snapshot->gpus)
        if (g.adapterKey == adapterKey(r)) return &g;
    return nullptr;
}

const analysis::SensorChannel* byPrefix(const Recording& r, const std::string& prefix, const std::string& suffix) {
    for (const auto& c : r.channels)
        if (c.metric.rfind(prefix, 0) == 0 && c.metric.ends_with(suffix)) return &c;
    return nullptr;
}

// The game's own video memory on the card it was recorded on. Windows counts it for each adapter separately, and another
// adapter's count can read zero throughout. The card's own total is recorded for the recording's adapter only, so its
// channel says which of the game's counts to take.
const analysis::SensorChannel* gameVideoMemory(const Recording& r) {
    const std::string base(sm::kGpuProcessMemDedicated);
    if (const auto* pooled = channelById(r, base + ".pooled")) return pooled;
    constexpr std::string_view head = "gpu.adapter.", tail = ".memory_dedicated_bytes";
    for (const auto& c : r.channels)
        if (c.metric.starts_with(head) && c.metric.ends_with(tail))
            return channelById(r, sm::gpuProcessMemId(base, c.metric.substr(head.size(), c.metric.size() - head.size() - tail.size())));
    return nullptr;
}

FlowPart diskPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"disk", "Game's drive", {}, {}};
    part.values.push_back(value("disk.read", "Read from the drive", "bytes_per_s", byPrefix(r, "disk.", ".read_bytes_per_s"), intervals,
                                "the whole drive, all programs"));
    part.values.push_back(value("disk.queue", "Requests waiting", "count", byPrefix(r, "disk.", ".queue_length"), intervals));
    part.values.push_back(value("disk.latency", "Time per read", "milliseconds", byPrefix(r, "disk.", ".avg_read_latency_ms"), intervals));
    part.values.push_back(value("disk.process_read", "Read by the game", "bytes_per_s", channelById(r, std::string(sm::kIoProcessRead)), intervals,
                                std::string(sm::kProcessIoNote)));
    return part;
}

FlowPart memoryPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"memory", "System memory", {}, {}};
    part.values.push_back(value("memory.working_set", "Game's working set", "bytes", channelById(r, std::string(sm::kMemProcessWorkingSet)), intervals));
    part.values.push_back(value("memory.private", "Game's private memory", "bytes", channelById(r, std::string(sm::kMemProcessPrivate)), intervals));
    part.values.push_back(value("memory.available", "Memory still free", "bytes", channelById(r, std::string(sm::kMemSystemAvailable)), intervals,
                                "the whole PC"));
    part.values.push_back(value("memory.commit", "Committed memory", "bytes", channelById(r, std::string(sm::kMemSystemCommit)), intervals, "all programs"));
    part.values.push_back(value("memory.faults", "Page faults", "per_s", channelById(r, std::string(sm::kMemProcessPageFaults)), intervals,
                                "includes faults served from memory"));
    return part;
}

FlowPart cpuPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"cpu", "Processor", "cpu", {}};
    part.values.push_back(value("cpu.cores", "Cores the game kept busy", "cores", channelById(r, std::string(sm::kCpuProcessCores)), intervals));
    part.values.push_back(value("cpu.system", "Processor busy", "percent", channelById(r, std::string(sm::kCpuSystemPercent)), intervals, "all programs"));
    part.values.push_back(value("cpu.busiest_thread", "Busiest thread", "percent", channelById(r, std::string(sm::kBusiestThreadCores)), intervals,
                                "share of one core", 100.0));
    part.values.push_back(value("cpu.power", "Processor power", "watts", channelById(r, std::string(sm::kCpuPackagePower)), intervals,
                                "the processor packages"));
    if (r.snapshot && r.snapshot->cpu.logicalProcessors > 0)
        part.values.push_back(fact("cpu.logical", "Logical processors", "count", r.snapshot->cpu.logicalProcessors, "hardware snapshot"));
    return part;
}

FlowPart pciePart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"pcie", "Link between processor and graphics card", {}, {}};
    const std::string key = adapterKey(r);
    const auto channel = [&](const char* suffix) { return channelById(r, sm::gpuDeviceId(key, suffix)); };
    part.values.push_back(value("pcie.to_card", "To the graphics card", "bytes_per_s", channel("pcie_rx_kb_per_s"), intervals,
                                "sampled now and then, device total", 1000.0));
    part.values.push_back(value("pcie.from_card", "From the graphics card", "bytes_per_s", channel("pcie_tx_kb_per_s"), intervals,
                                "sampled now and then, device total", 1000.0));
    part.values.push_back(value("pcie.gen", "Link generation", "generation", channel("pcie_gen"), intervals));
    part.values.push_back(value("pcie.width", "Link lanes", "lanes", channel("pcie_width"), intervals));
    return part;
}

FlowPart gpuPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"gpu", "Graphics card", {}, {}};
    const std::string key = adapterKey(r);
    const auto channel = [&](const char* suffix) { return channelById(r, sm::gpuDeviceId(key, suffix)); };
    part.values.push_back(value("gpu.util", "Graphics card busy", "percent", channel("utilization_percent"), intervals, "all programs on this card"));
    part.values.push_back(value("gpu.vram", "Video memory used", "bytes", channel("memory_used_bytes"), intervals, "device total, all programs"));
    part.values.push_back(value("gpu.vram_game", "Video memory by the game", "bytes", gameVideoMemory(r), intervals, "as Windows counts it"));
    const GpuInfo* gpu = recordedGpu(r);
    std::optional<double> totalVram, limit;
    if (gpu && gpu->dedicatedVramBytes.hasValue()) totalVram = static_cast<double>(*gpu->dedicatedVramBytes.value);
    if (gpu && gpu->powerLimitWatts.hasValue()) limit = *gpu->powerLimitWatts.value;
    part.values.push_back(fact("gpu.vram_total", "Video memory on the card", "bytes", totalVram, "hardware snapshot"));
    part.values.push_back(value("gpu.clock", "Graphics clock", "mhz", channel("clock_graphics_mhz"), intervals));
    part.values.push_back(value("gpu.memory_clock", "Memory clock", "mhz", channel("clock_memory_mhz"), intervals));
    part.values.push_back(value("gpu.temperature", "Temperature", "celsius", channel("temperature_c"), intervals));
    part.values.push_back(value("gpu.power", "Board power", "watts", channel("power_w"), intervals));
    part.values.push_back(fact("gpu.power_limit", "Power limit", "watts", limit, "hardware snapshot"));
    // Share of the samples that named each reason for holding the clock back.
    if (const auto* reasons = channel("clock_event_reasons")) {
        const auto found = readings(*reasons, intervals);
        struct Reason {
            std::uint64_t mask;
            const char* id;
            const char* label;
        };
        static constexpr Reason kReasons[] = {{0x4, "gpu.held_power", "Held back by the power limit"},
                                              {0x20 | 0x40, "gpu.held_heat", "Held back by temperature"},
                                              {0x8 | 0x80, "gpu.held_hardware", "Held back by a hardware slowdown"}};
        for (const auto& reason : kReasons) {
            std::optional<double> share;
            if (!found.empty()) {
                const auto n = std::count_if(found.begin(), found.end(),
                                             [&](double v) { return (static_cast<std::uint64_t>(v) & reason.mask) != 0; });
                share = 100.0 * static_cast<double>(n) / static_cast<double>(found.size());
            }
            part.values.push_back(fact(reason.id, reason.label, "percent", share, reasons->source, "share of the samples"));
        }
    }
    return part;
}

FlowPart displayPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"display", "Display", {}, {}};
    const double seconds = total(intervals);
    std::optional<double> drawn, shown;
    if (seconds > 0 && !r.frames.frames.empty()) {
        const auto n = std::count_if(r.frames.frames.begin(), r.frames.frames.end(),
                                     [&](const analysis::FramePoint& f) { return inside(intervals, f.seconds); });
        drawn = static_cast<double>(n) / seconds;
    }
    if (seconds > 0 && r.hasShownStream) {
        const auto n = std::count_if(r.shownSeconds.begin(), r.shownSeconds.end(), [&](double s) { return inside(intervals, s); });
        shown = static_cast<double>(n) / seconds;
    }
    part.values.push_back(fact("display.drawn", "Frames drawn each second", "fps", drawn, "PresentMon"));
    part.values.push_back(fact("display.shown", "Frames shown each second", "fps", shown, "PresentMon",
                               r.hasShownStream ? "" : "which frames reached the screen was not recorded"));
    std::optional<double> refresh;
    if (!r.observed.displays.empty()) refresh = r.observed.displays.back().refreshHz;
    part.values.push_back(fact("display.refresh", "Screen refresh rate", "hertz", refresh, "Windows"));
    if (r.observed.presentation)
        if (const std::string mode = analysis::windowModeText(r.observed.presentation->mode); !mode.empty())
            part.values.push_back({"display.mode", "Presented", "text", {}, {}, {}, MetricStatus::Ok, "PresentMon", mode});
    // With frame generation, how many of those the game rendered itself (from the D16 finding).
    if (const nlohmann::json* generation = triggered(r, "D16"))
        for (const auto& e : generation->value("evidence", nlohmann::json::array()))
            if (e.value("metric", "") == "rendered_frame_rate")
                part.values.push_back(fact("display.rendered", "Of which the game rendered", "fps", e.value("value", 0.0), "PresentMon",
                                           "while frame generation was on; read from the frames' processor and graphics times"));
    // Both are listed only when recorded: most games send no PC Latency events, and most PCs draw and show on one card.
    double sum = 0, worst = 0;
    std::size_t n = 0;
    for (const auto& [at, ms] : r.pcLatency)
        if (inside(intervals, at)) {
            sum += ms;
            worst = std::max(worst, ms);
            ++n;
        }
    if (n) {
        auto latency = fact("display.pc_latency", "Delay from input to screen", "milliseconds", sum / static_cast<double>(n),
                            "PresentMon", "as the game reports it (PC Latency)");
        latency.maximum = worst;
        part.values.push_back(std::move(latency));
    }
    std::size_t frames = 0, crossed = 0;
    for (const auto& [at, copy] : r.hybrid)
        if (inside(intervals, at)) {
            ++frames;
            crossed += copy;
        }
    if (crossed)
        part.values.push_back(fact("display.hybrid", "Frames copied between graphics cards", "percent",
                                   100.0 * static_cast<double>(crossed) / static_cast<double>(frames), "PresentMon"));
    return part;
}

FlowPart otherPart(const Recording& r, const Intervals& intervals) {
    FlowPart part{"other", "Other programs", {}, {}};
    FlowValue out{"other.cpu", "Processor used by other programs", "percent", {}, {}, {}, MetricStatus::NotCollected,
                  "Windows", "processor busy minus the game's share"};
    const auto* system = channelById(r, std::string(sm::kCpuSystemPercent));
    const auto* process = channelById(r, std::string(sm::kCpuProcessPercent));
    if (system && process) {
        std::map<std::int64_t, double> game;
        for (const auto& p : process->points)
            if (p.value) game[p.endNs] = *p.value;
        std::vector<double> rest;
        for (const auto& p : system->points)
            if (p.value && inside(intervals, static_cast<double>(p.endNs) / 1e9))
                if (const auto found = game.find(p.endNs); found != game.end()) rest.push_back(std::max(0.0, *p.value - found->second));
        const Stats s = statsOf(std::move(rest));
        out.average = s.average;
        out.p95 = s.p95;
        out.maximum = s.maximum;
        if (s.average) out.status = MetricStatus::Ok;
    }
    part.values.push_back(std::move(out));
    return part;
}

std::vector<FlowCore> coreBusy(const Recording& r, const Intervals& intervals) {
    std::vector<FlowCore> out;
    for (const auto& c : r.channels) {
        if (c.metric != std::string(sm::kCoreBusy)) continue;
        const Stats s = statsOf(readings(c, intervals));
        if (s.average) out.push_back({c.entityId, *s.average});
    }
    const auto number_ = [](const std::string& id) {
        const auto comma = id.find(',');
        return std::pair{std::atoi(id.c_str()), comma == std::string::npos ? 0 : std::atoi(id.c_str() + comma + 1)};
    };
    std::sort(out.begin(), out.end(), [&](const FlowCore& a, const FlowCore& b) { return number_(a.id) < number_(b.id); });
    return out;
}

// ---- marks ------------------------------------------------------------------------------------------------------------------------

std::vector<FlowMark> marksOf(const Recording& r) {
    std::vector<FlowMark> out;
    for (const auto& f : r.findings) {
        if (!f.is_object() || f.value("state", "") != "triggered") continue;
        const std::string rule = f.value("ruleId", "");
        std::string text = f.value("title", "");
        if (rule == "D03") text += " (one thread)";
        for (const auto& part : partsOfRule(rule))
            out.push_back({part, rule, f.value("id", ""), f.value("severity", ""), f.value("confidence", ""), text});
    }
    return out;
}

int confidenceRank(const nlohmann::json& f) {
    const std::string c = f.value("confidence", "");
    return c == "observed" ? 3 : c == "likely" ? 2 : c == "possible" ? 1 : 0;
}

// One point a second for the timeline.
std::vector<FlowSecond> seriesOf(const Recording& r) {
    const auto length = static_cast<int>(std::ceil(recordingSeconds(r)));
    std::vector<FlowSecond> out(static_cast<std::size_t>(std::max(0, length)));
    for (int i = 0; i < length; ++i) out[static_cast<std::size_t>(i)].seconds = i + 1;
    const auto slot = [&](double seconds) -> FlowSecond* {
        const auto i = static_cast<long long>(std::ceil(seconds)) - 1;
        return i >= 0 && i < static_cast<long long>(out.size()) ? &out[static_cast<std::size_t>(i)] : nullptr;
    };
    for (const auto& f : r.frames.frames)
        if (auto* s = slot(f.seconds); s && (!s->frameMs || f.ms > *s->frameMs)) s->frameMs = f.ms;
    const auto fill = [&](const analysis::SensorChannel* c, std::optional<double> FlowSecond::* field) {
        if (!c) return;
        for (const auto& p : c->points)
            if (p.value)
                if (auto* s = slot(static_cast<double>(p.endNs) / 1e9)) s->*field = *p.value;
    };
    const std::string key = adapterKey(r);
    fill(channelById(r, sm::gpuDeviceId(key, "utilization_percent")), &FlowSecond::gpuPercent);
    fill(channelById(r, std::string(sm::kCpuProcessCores)), &FlowSecond::cpuCores);
    fill(byPrefix(r, "disk.", ".read_bytes_per_s"), &FlowSecond::diskBytesPerSecond);
    return out;
}

std::string componentFor(const Recording& r, const PcModel& model, const std::string& part) {
    if (part == "cpu") return "cpu";
    if (part == "gpu" || part == "pcie") {
        // The model lists the adapters in the snapshot's order, software adapters left out.
        int index = 0;
        if (r.snapshot)
            for (const auto& g : r.snapshot->gpus) {
                if (g.isSoftware) continue;
                if (g.adapterKey == adapterKey(r)) return "gpu" + std::to_string(index);
                ++index;
            }
        return {};
    }
    const PcKind kind = part == "disk" ? PcKind::Drive : part == "memory" ? PcKind::MemorySlot : PcKind::Display;
    if (part != "disk" && part != "memory" && part != "display") return {};
    for (const auto& c : model.components)
        if (c.kind == kind && (kind != PcKind::Drive || c.holdsGame) && !c.empty) return c.id;
    return {};
}

// Puts the recordings one after another, so that every figure is taken over all their readings. Channel names that
// carry a number Windows may give differently each time (a drive, an adapter's memory) are made the same.
void append(Recording& into, const Recording& next, double offset) {
    const std::string memoryPrefix = std::string(sm::kGpuProcessMemDedicated) + ".";
    const auto offsetNs = static_cast<std::int64_t>(offset * 1e9);
    const auto* videoMemory = gameVideoMemory(next);
    for (const auto& channel : next.channels) {
        std::string metric = channel.metric;
        if (metric.rfind(memoryPrefix, 0) == 0) {
            if (&channel != videoMemory) continue;   // another adapter's count
            metric = memoryPrefix + "pooled";
        }
        else if (metric.rfind("disk.", 0) == 0)
            if (const auto dot = metric.find('.', 5); dot != std::string::npos) metric = "disk.0" + metric.substr(dot);
        const bool perEntity = metric == std::string(sm::kCoreBusy);
        auto found = std::find_if(into.channels.begin(), into.channels.end(), [&](const analysis::SensorChannel& c) {
            return c.metric == metric && (!perEntity || c.entityId == channel.entityId);
        });
        if (found == into.channels.end()) {
            into.channels.push_back(channel);
            into.channels.back().metric = metric;
            into.channels.back().points.clear();
            found = std::prev(into.channels.end());
        }
        for (auto point : channel.points) {
            point.startNs += offsetNs;
            point.endNs += offsetNs;
            found->points.push_back(point);
        }
    }
    for (auto frame : next.frames.frames) {
        frame.seconds += offset;
        into.frames.frames.push_back(frame);
    }
    for (const double seconds : next.shownSeconds) into.shownSeconds.push_back(seconds + offset);
    into.hasShownStream = into.hasShownStream && next.hasShownStream;
    for (const auto& [at, ms] : next.pcLatency) into.pcLatency.emplace_back(at + offset, ms);
    for (const auto& [at, crossed] : next.hybrid) into.hybrid.emplace_back(at + offset, crossed);
}

void fillParts(const Recording& r, FlowView& view) {
    if (r.snapshot) view.model = buildPcModel(*r.snapshot, r.gameProgram);
    view.parts = {diskPart(r, view.intervals),  memoryPart(r, view.intervals), cpuPart(r, view.intervals),
                  pciePart(r, view.intervals),  gpuPart(r, view.intervals),    displayPart(r, view.intervals),
                  otherPart(r, view.intervals)};
    for (auto& part : view.parts) part.componentId = componentFor(r, view.model, part.id);
    view.cores = coreBusy(r, view.intervals);
}

}  // namespace

std::vector<std::string> partsOfRule(const std::string& rule) {
    static const std::map<std::string, std::vector<std::string>> table = {
        {"D01", {"gpu"}},    {"D02", {"cpu"}},     {"D03", {"cpu"}},          {"D04", {"memory"}},   {"D05", {"gpu"}},
        {"D06", {"disk"}},   {"D07", {"pcie"}},    {"D08", {"gpu", "disk"}},  {"D09", {"memory"}},   {"D10", {"gpu"}},
        {"D11", {"display"}}, {"D12", {"other"}},  {"D13", {"display"}},      {"D14", {"timeline"}}, {"D15", {"other"}},
        {"D16", {"display"}}};
    const auto found = table.find(rule);
    return found == table.end() ? std::vector<std::string>{} : found->second;
}

Pace paceFrom(const nlohmann::json& findings) {
    Recording r;
    r.findings = findings;
    const nlohmann::json* gpu = triggered(r, "D01");
    const nlohmann::json* cpu = triggered(r, "D02");
    const nlohmann::json* cap = triggered(r, "D11");
    const auto say = [](const char* by, const nlohmann::json& f, const std::string& text) {
        return Pace{by, text + " (" + f.value("confidence", std::string("possible")) + ")"};
    };
    if (cap && confidenceRank(*cap) >= std::max(gpu ? confidenceRank(*gpu) : 0, cpu ? confidenceRank(*cpu) : 0))
        return say("display_cap", *cap, "A frame cap or vertical sync set the pace");
    if (gpu && (!cpu || confidenceRank(*gpu) >= confidenceRank(*cpu))) return say("gpu", *gpu, "The graphics card set the pace");
    if (cpu) return say("cpu", *cpu, "The processor set the pace");
    return {};
}

Result<FlowView> loadPooledFlow(storage::Store& store, const std::vector<SessionId>& sessions) {
    if (sessions.empty()) return makeError(ErrorCode::NotFound, Subsystem::Analysis, "There are no recordings to add together.");
    Recording all;
    double offset = 0;
    bool first = true;
    for (const auto& id : sessions) {
        LUDORIS_TRY(loaded, loadRecording(store, id));
        Recording& next = loaded.value();
        if (first) {
            all.session = next.session;
            all.gameProgram = next.gameProgram;
            all.snapshot = next.snapshot;
            all.observed = next.observed;
            all.hasShownStream = next.hasShownStream;
            first = false;
        }
        append(all, next, offset);
        offset += recordingSeconds(next) + 1.0;   // a gap, so that no second holds readings of two recordings
    }
    FlowView view;
    view.session = all.session.id;
    view.game = all.session.gameId;
    view.windowText = sessions.size() == 1 ? std::string("One recording") : "All " + std::to_string(sessions.size()) + " recordings";
    view.intervals = {{0.0, offset}};
    // The gaps are not recorded time.
    view.recordingSeconds = offset - static_cast<double>(sessions.size());
    view.seconds = view.recordingSeconds;
    fillParts(all, view);
    // Per-second figures divide by the recorded time, not by the stretch that includes the gaps.
    for (auto& part : view.parts) {
        if (part.id != "display") continue;
        for (auto& v : part.values) {
            if (!v.average || (v.id != "display.drawn" && v.id != "display.shown")) continue;
            v.average = *v.average * offset / view.seconds;
        }
    }
    view.paceBy = "not_determined";
    view.paceText.clear();
    return view;
}

const FlowValue* FlowPart::find(const std::string& valueId) const {
    for (const auto& v : values)
        if (v.id == valueId) return &v;
    return nullptr;
}

const FlowPart* FlowView::part(const std::string& id) const {
    for (const auto& p : parts)
        if (p.id == id) return &p;
    return nullptr;
}

Result<FlowView> loadFlow(storage::Store& store, const SessionId& session, const FlowWindow& window) {
    LUDORIS_TRY(loaded, loadRecording(store, session));
    const Recording& r = loaded.value();
    FlowView view;
    view.session = session;
    view.game = r.session.gameId;
    view.recordingSeconds = recordingSeconds(r);
    const double end = view.recordingSeconds + 1e-6;   // the last frame ends exactly at the end
    switch (window.kind) {
        case FlowWindow::Kind::Whole:
            view.intervals = {{0.0, end}};
            view.windowText = "The whole recording";
            break;
        case FlowWindow::Kind::Range:
            if (!(window.toSeconds > window.fromSeconds))
                return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The end of the range must be after its start.");
            view.intervals = {{window.fromSeconds, window.toSeconds}};
            view.windowText = clock(window.fromSeconds) + " to " + clock(window.toSeconds);
            break;
        case FlowWindow::Kind::Slowest:
            view.intervals = slowest(r);
            view.windowText = "The slowest moments";
            break;
        case FlowWindow::Kind::Finding:
            view.intervals = findingIntervals(r, window.ruleId);
            if (view.intervals.empty())
                return makeError(ErrorCode::NotFound, Subsystem::Analysis, "This recording has no finding " + window.ruleId + ".");
            view.windowText = "While " + window.ruleId + " applied";
            break;
    }
    // Nothing outside the recording counts, so that per-second figures divide by the time that was recorded.
    for (auto& [from, to] : view.intervals) to = std::min(to, end);
    view.intervals = merged(std::move(view.intervals));
    view.seconds = total(view.intervals);
    const Pace pace = paceFrom(r.findings);
    view.paceBy = pace.by;
    view.paceText = pace.text;
    fillParts(r, view);
    view.marks = marksOf(r);
    view.series = seriesOf(r);
    return view;
}

std::string flowValueText(const FlowValue& value, bool peak) {
    const auto& v = peak ? value.maximum : value.average;
    if (value.unit == "text") return value.note.empty() ? std::string(kDash) : value.note;
    if (!v) return kDash;
    if (value.unit == "percent") return number(*v, 0) + " %";
    if (value.unit == "bytes") return bytes(static_cast<std::int64_t>(*v));
    if (value.unit == "bytes_per_s") return bytes(static_cast<std::int64_t>(*v)) + "/s";
    if (value.unit == "watts") return number(*v, 0) + " W";
    if (value.unit == "celsius") return number(*v, 0) + " \xC2\xB0""C";
    if (value.unit == "mhz") return number(*v, 0) + " MHz";
    if (value.unit == "milliseconds") return number(*v, 1) + " ms";
    if (value.unit == "cores") return number(*v, 1);
    if (value.unit == "fps") return number(*v, 0);
    if (value.unit == "hertz") return number(*v, 0) + " Hz";
    if (value.unit == "per_s") return number(*v, 0) + "/s";
    if (value.unit == "generation") return number(*v, 0) + ".0";
    if (value.unit == "lanes") return "\xC3\x97" + number(*v, 0);
    return number(*v, std::fabs(*v - std::round(*v)) < 0.05 ? 0 : 1);
}

void to_json(nlohmann::json& j, const FlowView& view) {
    const auto optional = [](const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); };
    nlohmann::json parts = nlohmann::json::array();
    for (const auto& p : view.parts) {
        nlohmann::json values = nlohmann::json::array();
        for (const auto& v : p.values)
            values.push_back({{"id", v.id}, {"label", v.label}, {"unit", v.unit}, {"average", optional(v.average)}, {"p95", optional(v.p95)},
                              {"maximum", optional(v.maximum)}, {"status", v.status}, {"source", v.source}, {"note", v.note},
                              {"text", flowValueText(v)}});
        parts.push_back({{"id", p.id}, {"title", p.title}, {"component", p.componentId}, {"values", values}});
    }
    nlohmann::json marks = nlohmann::json::array();
    for (const auto& m : view.marks) {
        marks.push_back({{"part", m.partId}, {"rule", m.ruleId}, {"finding", m.findingId}, {"severity", m.severity},
                         {"confidence", m.confidence}, {"text", m.text}});
        if (m.of > 0) {
            marks.back()["recordings"] = m.recordings;
            marks.back()["of"] = m.of;
        }
    }
    nlohmann::json cores = nlohmann::json::array();
    for (const auto& c : view.cores) cores.push_back({{"core", c.id}, {"busyPercent", c.averagePercent}});
    nlohmann::json series = nlohmann::json::array();
    for (const auto& s : view.series)
        series.push_back({{"seconds", s.seconds}, {"frameMs", optional(s.frameMs)}, {"gpuPercent", optional(s.gpuPercent)},
                          {"cpuCores", optional(s.cpuCores)}, {"diskBytesPerSecond", optional(s.diskBytesPerSecond)}});
    nlohmann::json intervals = nlohmann::json::array();
    for (const auto& [from, to] : view.intervals) intervals.push_back({from, to});
    nlohmann::json model = view.model;
    j = {{"session", view.session},         {"game", view.game},       {"window", view.windowText}, {"seconds", view.seconds},
         {"recordingSeconds", view.recordingSeconds}, {"intervals", intervals},
         {"pace", {{"by", view.paceBy}, {"text", view.paceText}}},       {"parts", parts},            {"cores", cores},
         {"marks", marks},                  {"series", series},        {"model", model}};
}

}  // namespace ludoris::application
