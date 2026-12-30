#include "traits_explain.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/sensors/sensor_series.h"
#include "../capture/sensors/sensor_metrics.h"
#include "../inspection/gamecode/symbol_names.h"
#include "../inspection/inspection_service.h"
#include "../inspection/settings/nvidia_profile.h"
#include "../platform/text.h"
#include "../storage/repositories.h"
#include "format.h"
#include "game_profile.h"
#include "settings_capture.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ludoris::application {

namespace traits = analysis::traits;
namespace st = inspection::settings;
using storage::Connection;

namespace {

// ---- gathering ----

std::vector<traits::SettingValue> settingValues(const st::SettingsSnapshot& s) {
    std::vector<traits::SettingValue> out;
    for (const auto& file : s.games) {
        if (file.status != MetricStatus::Ok) continue;
        for (const auto& item : file.items)
            out.push_back({std::string(toString(item.meaning)), item.key, item.value, "game settings"});
    }
    if (s.nvidia && s.nvidia->status == MetricStatus::Ok) {
        for (const auto& n : s.nvidia->settings) {
            if (n.name == "max_frame_rate") out.push_back({"frame_cap", n.name, std::to_string(n.raw), "NVIDIA profile"});
            else if (n.name == "vertical_sync") out.push_back({"vsync", n.name, n.text, "NVIDIA profile"});
            else if (n.name.rfind("gsync", 0) == 0) out.push_back({"gsync", n.name, n.text, "NVIDIA profile"});
            else if (n.name == "max_pre_rendered_frames") out.push_back({"low_latency", n.name, n.text, "NVIDIA profile"});
        }
    }
    return out;
}

struct PrimaryStream {
    std::optional<std::int64_t> sid;
};

Result<PrimaryStream> primaryStream(Connection& db, const SessionId& session) {
    LUDORIS_TRY(stmt, db.prepare("SELECT s.sid FROM session_streams s WHERE s.session_id = ? ORDER BY "
                                 "CASE s.domain WHEN 'app_frame' THEN 0 WHEN 'app_present' THEN 1 ELSE 2 END, "
                                 "(SELECT COUNT(*) FROM frame_intervals f WHERE f.session_sid = "
                                 "(SELECT sid FROM sessions WHERE id = s.session_id) AND f.stream_sid = s.sid) DESC, s.sid LIMIT 1;"));
    stmt.value().bind(1, session.toString());
    LUDORIS_TRY(row, stmt.value().step());
    PrimaryStream out;
    if (row.value()) out.sid = stmt.value().i64(0);
    return out;
}

Status readSummaries(Connection& db, const SessionId& session, traits::Recording& r) {
    LUDORIS_TRY(stmt, db.prepare("SELECT domain, metrics_json FROM summaries WHERE session_id = ? AND selector = ?;"));
    stmt.value().bind(1, session.toString()).bind(2, std::string(storage::kWholeSessionSelector));
    std::optional<double> present;
    for (;;) {
        LUDORIS_TRY(row, stmt.value().step());
        if (!row.value()) break;
        const std::string domain = stmt.value().text(0);
        const auto metrics = nlohmann::json::parse(stmt.value().text(1), nullptr, false);
        if (!metrics.is_object()) continue;
        const auto it = metrics.find("avgFps");
        if (it == metrics.end() || !it->is_number()) continue;
        if (domain == "app_frame") r.drawnFps = it->get<double>();
        else if (domain == "app_present") present = it->get<double>();
        else if (domain == "displayed") r.shownFps = it->get<double>();
    }
    if (!r.drawnFps) r.drawnFps = present;
    return Ok();
}

Status readFindings(Connection& db, const SessionId& session, traits::Recording& r) {
    LUDORIS_TRY(stmt, db.prepare("SELECT explanation_json FROM findings WHERE session_id = ?;"));
    stmt.value().bind(1, session.toString());
    for (;;) {
        LUDORIS_TRY(row, stmt.value().step());
        if (!row.value()) return Ok();
        const auto f = nlohmann::json::parse(stmt.value().text(0), nullptr, false);
        if (!f.is_object() || f.value("state", std::string()) != "triggered") continue;
        traits::FindingFact fact{f.value("ruleId", std::string()), f.value("classification", std::string()), {}};
        for (const auto& e : f.value("evidence", nlohmann::json::array()))
            if (e.contains("value") && e["value"].is_number())
                fact.evidence[e.value("metric", std::string())] = e["value"].get<double>();
        r.findings.push_back(std::move(fact));
    }
}

Status readFrameAverages(Connection& db, const SessionId& session, std::int64_t streamSid, traits::Recording& r) {
    LUDORIS_TRY(stmt, db.prepare("SELECT AVG(ms_until_displayed), AVG(ms_in_present_api), AVG(ms_gpu_latency), "
                                 "AVG(ABS(ms_animation_error)), AVG(CASE WHEN ms_pc_latency < 500 THEN ms_pc_latency END) FROM frame_intervals WHERE session_sid = "
                                 "(SELECT sid FROM sessions WHERE id = ?) AND stream_sid = ?;"));
    stmt.value().bind(1, session.toString()).bind(2, streamSid);
    LUDORIS_TRY(row, stmt.value().step());
    if (!row.value()) return Ok();
    r.untilDisplayedMs = stmt.value().optF64(0);
    r.inPresentMs = stmt.value().optF64(1);
    r.gpuLatencyMs = stmt.value().optF64(2);
    r.animationErrorMs = stmt.value().optF64(3);
    r.pcLatencyMs = stmt.value().optF64(4);
    return Ok();
}

std::vector<double> valuesOf(const analysis::SensorChannel& c) {
    std::vector<double> out;
    for (const auto& p : c.points)
        if (p.value) out.push_back(*p.value);
    return out;
}

std::optional<double> mean(const std::vector<double>& v) {
    if (v.empty()) return std::nullopt;
    double sum = 0;
    for (double x : v) sum += x;
    return sum / static_cast<double>(v.size());
}

std::optional<double> percentile95(std::vector<double> v) {
    if (v.empty()) return std::nullopt;
    std::sort(v.begin(), v.end());
    return v[static_cast<std::size_t>(0.95 * static_cast<double>(v.size() - 1))];
}

std::optional<double> highest(const std::vector<double>& v) {
    if (v.empty()) return std::nullopt;
    return *std::max_element(v.begin(), v.end());
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// The busiest thread in each second that held one of the recording's slowest 1 % of frames.
Status readBusiestInSlowSeconds(Connection& db, const SessionId& session, std::int64_t streamSid,
                                const std::vector<analysis::SensorChannel>& channels, traits::Recording& r) {
    std::map<std::int64_t, const analysis::SensorChannel*> threads;
    for (const auto& c : channels)
        if (c.metric == std::string(capture::sensor_metrics::kThreadCores)) threads[std::atoll(c.entityId.c_str())] = &c;
    if (threads.empty()) return Ok();
    LUDORIS_TRY(stmt, db.prepare("SELECT elapsed_ns, duration_ms FROM frame_intervals WHERE session_sid = "
                                 "(SELECT sid FROM sessions WHERE id = ?) AND stream_sid = ? AND duration_ms > 0;"));
    stmt.value().bind(1, session.toString()).bind(2, streamSid);
    std::vector<std::pair<std::int64_t, double>> frames;
    for (;;) {
        LUDORIS_TRY(row, stmt.value().step());
        if (!row.value()) break;
        frames.emplace_back(stmt.value().i64(0) / 1'000'000'000, stmt.value().f64(1));
    }
    if (frames.size() < 100) return Ok();
    std::vector<double> ms;
    for (const auto& [second, duration] : frames) ms.push_back(duration);
    const auto at = static_cast<std::size_t>(0.99 * static_cast<double>(ms.size() - 1));
    std::nth_element(ms.begin(), ms.begin() + static_cast<std::ptrdiff_t>(at), ms.end());
    std::set<std::int64_t> slow;
    for (const auto& [second, duration] : frames)
        if (duration >= ms[at]) slow.insert(second);
    std::map<std::int64_t, std::pair<double, std::int64_t>> busiest;   // second -> {cores, thread}
    for (const auto& [number, channel] : threads)
        for (const auto& p : channel->points) {
            if (!p.value) continue;
            // A reading covers the second that ends at its time.
            const std::int64_t second = (p.endNs - 1) / 1'000'000'000;
            if (!slow.count(second)) continue;
            auto& best = busiest[second];
            if (*p.value > best.first) best = {*p.value, number};
        }
    for (const auto& [second, best] : busiest)
        if (best.second > 0) r.busiestInSlowSeconds.push_back(static_cast<int>(best.second));
    return Ok();
}

void readChannels(const std::vector<analysis::SensorChannel>& channels, traits::Recording& r) {
    std::map<std::int64_t, double> etwPerBin;   // busiest thread of each trace bin, in cores
    std::optional<double> gpu3d, compute, copy;
    for (const auto& c : channels) {
        const auto& m = c.metric;
        if (startsWith(m, "gpu.process.engine.")) {
            const auto average = mean(valuesOf(c));
            if (!average) continue;
            if (m.find(".3d.") != std::string::npos) gpu3d = gpu3d.value_or(0) + *average;
            else if (m.find("compute") != std::string::npos) compute = compute.value_or(0) + *average;
            else if (m.find("copy") != std::string::npos) copy = copy.value_or(0) + *average;
        } else if (m == "cpu.process.busiest_thread_cores") {
            r.busiestThreadCores = percentile95(valuesOf(c));
        } else if (m == "etw.thread.cpu_ms") {
            r.detailed = true;
            for (const auto& p : c.points) {
                if (!p.value || p.endNs <= p.startNs) continue;
                double& best = etwPerBin[p.startNs];
                best = std::max(best, *p.value / (static_cast<double>(p.endNs - p.startNs) / 1e6));
            }
        } else if (m == "cpu.process.cores") {
            r.processCores = mean(valuesOf(c));
        } else if (m == "memory.process.private_bytes") {
            const auto values = valuesOf(c);
            if (values.empty()) continue;
            r.privateStart = values.front();
            r.privateEarly = values[values.size() / 4];
            r.privateEnd = values.back();
            r.privatePeak = highest(values);
        } else if (m == "mem.process.virtual_bytes") {
            r.virtualPeak = highest(valuesOf(c));
        } else if (startsWith(m, "gpu.process.memory_dedicated_bytes.")) {
            if (const auto peak = highest(valuesOf(c))) r.vramPeak = std::max(r.vramPeak.value_or(0), *peak);
        } else if (m == "io.process.read_bytes_per_s") {
            if (c.points.empty()) continue;
            const std::int64_t first = c.points.front().startNs, last = c.points.back().endNs;
            const std::int64_t quarter = first + (last - first) / 4;
            double early = 0, later = 0;
            bool any = false;
            for (const auto& p : c.points) {
                if (!p.value) continue;
                any = true;
                const double bytes = *p.value * static_cast<double>(p.endNs - p.startNs) / 1e9;
                (p.startNs + (p.endNs - p.startNs) / 2 < quarter ? early : later) += bytes;
            }
            if (any) {
                r.readBytesEarly = early;
                r.readBytesLater = later;
            }
        } else if (m == "etw.process.hard_faults") {
            r.detailed = true;
            double sum = 0;
            for (double v : valuesOf(c)) sum += v;
            r.hardFaults = sum;
        }
    }
    r.gpu3dPercent = gpu3d;
    r.gpuComputePercent = compute;
    r.gpuCopyPercent = copy;
    if (!etwPerBin.empty()) {
        std::vector<double> best;
        for (const auto& [bin, cores] : etwPerBin) best.push_back(cores);
        r.busiestThreadCores = percentile95(std::move(best));
    }
}

Result<traits::Recording> readRecording(Connection& db, const storage::SessionRow& s) {
    traits::Recording r;
    r.sessionId = s.id.toString();
    if (s.activeDurationNs) r.seconds = static_cast<double>(*s.activeDurationNs) / 1e9;
    if (!s.conditions.empty()) {
        try {
            TestConditions conditions;
            from_json(s.conditions, conditions);
            r.route = conditions.routeId;
            if (conditions.frameGeneration.value && *conditions.frameGeneration.value != OnOffUnknown::Unknown)
                r.frameGenerationOn = *conditions.frameGeneration.value == OnOffUnknown::On;
        } catch (const std::exception&) {
            // Damaged conditions leave the recording usable for everything else.
        }
    }
    LUDORIS_TRY(primary, primaryStream(db, s.id));
    LUDORIS_TRY(observed, analysis::loadObservations(db, s.id, primary.value().sid));
    r.observed = std::move(observed.value());
    LUDORIS_CHECK(readSummaries(db, s.id, r));
    LUDORIS_CHECK(readFindings(db, s.id, r));
    if (primary.value().sid) LUDORIS_CHECK(readFrameAverages(db, s.id, *primary.value().sid, r));
    LUDORIS_TRY(channels, analysis::loadSensorChannels(db, s.id));
    readChannels(channels.value(), r);
    if (primary.value().sid)
        LUDORIS_CHECK(readBusiestInSlowSeconds(db, s.id, *primary.value().sid, channels.value(), r));
    if (const auto snapshot = snapshotFromFacts(r.observed.facts)) r.settings = settingValues(*snapshot);
    if (std::any_of(r.observed.facts.begin(), r.observed.facts.end(),
                    [](const storage::FactRow& f) { return f.kind == "modules_summary"; }))
        r.detailed = true;
    if (s.snapshotId && s.adapterKey) {
        LUDORIS_TRY(snapshot, storage::snapshots::get(db, *s.snapshotId));
        for (const auto& gpu : snapshot.value().gpus)
            if (gpu.adapterKey == *s.adapterKey && gpu.dedicatedVramBytes.hasValue())
                r.vramCapacity = static_cast<double>(*gpu.dedicatedVramBytes.value);
    }
    return r;
}

Status readFiles(storage::Store& store, const GameId& game, traits::Inputs& in) {
    inspection::InspectionService service(store);
    LUDORIS_TRY(latest, service.latest(game));
    if (!latest.value() || latest.value()->record.status == InspectionStatus::Failed) return Ok();
    const auto& result = *latest.value();
    in.inspected = true;
    if (const auto it = result.record.facts.find("protection"); it != result.record.facts.end() && it->is_object())
        in.encryptedCode = it->value("codeStoredEncrypted", false);
    if (const auto it = result.record.facts.find("engine"); it != result.record.facts.end() && it->is_object())
        in.engine = it->value("engine", "");
    const auto labels = ruleLabels();
    for (const auto& e : result.evidence) {
        if (e.status != MetricStatus::Ok) continue;
        traits::FileItem item;
        item.ruleId = e.ruleId;
        item.area = std::string(toString(e.area));
        item.source = e.source;
        item.module = e.moduleName.value_or(std::string());
        const auto label = labels.find(e.ruleId);
        item.label = label == labels.end() ? e.ruleId : label->second;
        item.strong = e.strength == EvidenceStrength::Strong;
        if (e.area == EvidenceArea::AntiCheat) in.antiCheat = true;
        in.files.push_back(std::move(item));
    }
    return Ok();
}

// ---- words ----

using traits::Level;
using traits::Trait;
using traits::Why;

std::string join(const std::vector<std::string>& names) {
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i) out += i + 1 == names.size() ? " and " : ", ";
        out += names[i];
    }
    return out;
}

double get(const Trait& t, const char* key, double fallback = 0) {
    const auto it = t.numbers.find(key);
    return it == t.numbers.end() ? fallback : it->second;
}

std::string size(double b) { return bytes(std::optional<std::int64_t>(static_cast<std::int64_t>(b))); }
std::string whole(double v) { return number(std::optional<double>(v), 0); }
std::string percent(double share) { return whole(100 * share) + " %"; }

std::string titleOf(const std::string& id) {
    static const std::map<std::string, std::string> titles = {
        {"graphics_api", "Graphics library"}, {"window_mode", "Window mode"}, {"vsync", "VSync"},
        {"variable_refresh", "Variable refresh rate"}, {"frame_cap", "Frame cap"}, {"upscaler", "Upscaling"},
        {"frame_generation", "Frame generation"}, {"gpu_work", "Work on the graphics card"}, {"busy_thread", "Busiest thread"},
        {"worker_threads", "Threads at work"}, {"thread_roles", "Thread names"},
        {"engine_busiest", "Busiest engine thread in slow moments"}, {"wake_pairs", "Threads waking each other"},
        {"core_movement", "Movement between cores"}, {"processor_time", "Where processor time goes"},
        {"busy_code", "Busiest files of code"}, {"hot_code", "Busiest functions"}, {"memory_reserve", "Memory reserved ahead"}, {"memory_growth", "Memory over time"},
        {"memory_reuse", "Memory across repeats"}, {"allocation_churn", "Memory requests"}, {"paging", "Paging"},
        {"gpu_memory", "Graphics memory"}, {"streaming", "Loading during play"}, {"loading_technology", "Loading technology"},
        {"shader_compilation", "Shader compilation"}, {"frames_shown", "Frames drawn and shown"},
        {"time_to_screen", "Time to the screen"}, {"smoothness", "Animation smoothness"}, {"display_mode", "Screen mode"},
        {"middleware", "Libraries in the game"}, {"foreign_code", "Other programs\xE2\x80\x99 code"}, {"protection", "Protection"}};
    const auto it = titles.find(id);
    return it == titles.end() ? id : it->second;
}

std::string experimentLabelOf(const std::string& id) {
    static const std::map<std::string, std::string> labels = {
        {"gpu_limit", "Is the graphics card the limit?"}, {"cpu_limit", "Is the processor side the limit?"},
        {"vram", "Is graphics memory tight?"}, {"loading", "Are the hitches from loading?"},
        {"shader", "Are the hitches from shader compilation?"}, {"memory_growth", "Does memory keep growing?"},
        {"display_cap", "Is the screen or a cap the limit?"}, {"interference", "Does another program interfere?"}};
    const auto it = labels.find(id);
    return it == labels.end() ? std::string() : it->second;
}

std::string whyText(const Trait& t) {
    switch (t.why.value_or(Why::NotReported)) {
        case Why::NotRecorded: return "Not recorded yet. Record the game, ideally for a few minutes, to answer this.";
        case Why::NeedsAdministrator:
            return "Needs a detailed recording: start Ludoris as administrator, turn on the detailed trace and record the game.";
        case Why::NotInspected: return "The game\xE2\x80\x99s files have not been inspected yet.";
        case Why::NoSettings: return "No settings file with this setting was found. You can choose the game\xE2\x80\x99s settings file.";
        case Why::EncryptedCode: return "The program\xE2\x80\x99s code is stored encrypted, so its files do not show this.";
        case Why::NotReported: return "The recordings so far do not show this.";
        case Why::ThreadsSkipped:
            return "Threads are not opened for games with anti-cheat software, or when thread recording is turned off.";
    }
    return {};
}

std::string windowPhrase(const std::string& value) {
    if (value == "exclusive") return "in exclusive full screen";
    if (value == "direct") return "full screen or borderless, sending frames straight to the screen";
    if (value == "overlay_plane") return "borderless or windowed, shown through a hardware overlay";
    if (value == "composed") return "in a window or borderless, composed by the Windows desktop";
    if (value == "borderless") return "borderless";
    if (value == "windowed") return "in a window";
    return value;
}

std::string roleWords(const std::string& role) {
    if (role == "game") return "the game\xE2\x80\x99s own code";
    if (role == "nvidia_driver" || role == "amd_driver" || role == "intel_driver") return "the graphics driver";
    if (role == "windows") return "Windows";
    if (role == "kernel") return "the Windows core";
    if (role == "graphics_runtime" || role == "d3d12_agility") return "graphics libraries";
    if (role == "shader_compiler") return "the shader compiler";
    if (role == "upscaler" || role == "frame_generation") return "upscaling libraries";
    if (role == "overlay") return "overlays";
    if (role == "capture_tool") return "capture programs";
    if (role == "game_library") return "other libraries of the game";
    if (role == "audio" || role == "physics" || role == "video" || role == "scripting") return role + " libraries";
    if (role == "unresolved") return "code that could not be placed";
    return "other code";
}

std::string textOf(const Trait& t) {
    const bool sure = t.level == Level::Observed;
    const std::string shows = sure ? "" : "seems to ";
    const auto verb = [&](const char* direct, const char* estimated) { return std::string(sure ? direct : estimated); };
    const auto& id = t.id;
    const auto& v = t.value;
    if (t.level == Level::Unknown) return whyText(t);
    if (id == "graphics_api") {
        if (sure) return "The game loaded " + join(t.names) + ".";
        const auto from = [&](char letter) {
            return std::any_of(t.sources.begin(), t.sources.end(), [&](const auto& s) { return s.letter == letter; });
        };
        if (!from('F'))
            return "Frames were handed to Windows the way " + join(t.names) + " does it; the library itself has not been seen.";
        if (t.names.size() > 1) return "The files reference " + join(t.names) + "; which one runs during play is not shown yet.";
        return "The files reference " + join(t.names) +
               (from('P') ? ", and the way frames reach Windows fits that. The loaded library has not been seen."
                          : "; that it is used during play is not shown yet.");
    }
    if (id == "window_mode") return "The game seems to run " + windowPhrase(v) + " (presentation mode).";
    if (id == "vsync") return "VSync seems to be " + v + " (sync interval).";
    if (id == "variable_refresh")
        return v == "off" ? "Variable refresh (G-SYNC) is off in the driver settings."
                          : "The screen seems to follow the game\xE2\x80\x99s frame rate (variable refresh).";
    if (id == "frame_cap") {
        const std::string measured = whole(get(t, "measured_fps"));
        std::string out;
        if (v == "capped") out = "Frames " + verb("are", "seem to be") + " held at about " + measured + " per second (frame cap).";
        else if (v == "display")
            out = "Frames seem to be paced by the screen at about " + measured + " per second (VSync or refresh rate).";
        else if (v == "set")
            out = "A frame cap is set (" + whole(get(t, "game_fps") > 0 ? get(t, "game_fps") : get(t, "driver_fps")) +
                  " per second); no recording shows frames held there.";
        else out = "No frame cap is set in the settings that were read.";
        if (t.numbers.count("game_fps")) out += " The game\xE2\x80\x99s settings say " + whole(get(t, "game_fps")) + ".";
        if (t.numbers.count("driver_fps")) out += " The driver is set to " + whole(get(t, "driver_fps")) + ".";
        return out;
    }
    if (id == "upscaler" || id == "frame_generation") {
        if (v == "loaded") return "The game loaded " + join(t.names) + ". Loading it does not show that it was turned on.";
        if (v == "available") return "The files carry " + join(t.names) + ". That does not show it is turned on.";
        return "No sign of it was found in the files.";
    }
    if (id == "gpu_work") {
        std::string out = "The game\xE2\x80\x99s work on the graphics card was " + whole(get(t, "3d_percent")) + " % 3D";
        if (get(t, "compute_percent") >= 0.5) out += ", " + whole(get(t, "compute_percent")) + " % compute";
        if (get(t, "copy_percent") >= 0.5) out += ", " + whole(get(t, "copy_percent")) + " % copy";
        return out + " (graphics engines).";
    }
    if (id == "busy_thread")
        return v == "yes" ? "One thread " + verb("used", "seems to use") + " close to a whole processor core (" +
                                number(std::optional<double>(get(t, "cores")), 2) + " cores)."
                          : "No single thread came close to a whole core; the busiest used " +
                                number(std::optional<double>(get(t, "cores")), 2) + " of a core.";
    if (id == "worker_threads")
        return whole(get(t, "active")) + (whole(get(t, "active")) == "1" ? " thread" : " threads") +
               " used a noticeable share of processor time, out of " + whole(get(t, "seen")) +
               " seen.";
    if (id == "engine_busiest") {
        const std::string who = v == "game" ? "the game thread" : v == "render" ? "the render thread" : v == "rhi" ? "the graphics submission thread"
                                : v == "workers" ? "a worker thread" : v == "audio" ? "a sound thread" : v == "loading" ? "a loading thread"
                                : v == "cleanup" ? "a memory clean-up thread" : "a shader thread";
        return "In " + percent(get(t, "share")) + " of the seconds with the slowest frames, " + who + " was the busiest thread.";
    }
    if (id == "thread_roles" && v == "engine") {
        std::vector<std::string> parts;
        for (const auto& role : t.names) {
            const std::string what = role == "game" ? "the game (main) thread" : role == "render" ? "rendering" : role == "rhi" ? "sending work to the graphics card"
                                     : role == "workers" ? "workers" : role == "audio" ? "sound" : role == "loading" ? "loading"
                                     : role == "cleanup" ? "memory clean-up" : "shader preparation";
            parts.push_back(what + " (" + whole(get(t, role.c_str())) + ")");
        }
        return "Threads by the engine\xE2\x80\x99s own names: " + join(parts) + ". A name says what it was meant for, not what it did.";
    }
    if (id == "thread_roles")
        return "Thread names suggest threads for " + join(t.names) + ". A name says what it was meant for, not what it did.";
    if (id == "wake_pairs") return "Some threads seem to hand work to each other: " + join(t.names) + " (wake-ups).";
    if (id == "core_movement") {
        if (v == "one_group") return "This processor\xE2\x80\x99s cores form one group, so there is nothing to move between.";
        return v == "moves" ? "The busiest thread moved between groups of processor cores while running."
                            : "The busiest thread mostly stayed within one group of processor cores.";
    }
    if (id == "processor_time" || id == "busy_code") {
        std::vector<std::string> parts;
        for (const auto& name : t.names)
            parts.push_back((id == "processor_time" ? roleWords(name) : name) + " " + percent(get(t, name.c_str())));
        return "Processor samples in the game: " + join(parts) + ".";
    }
    if (id == "hot_code") {
        std::vector<std::string> parts;
        for (const auto& name : t.names) parts.push_back(name + " " + percent(get(t, name.c_str())));
        std::string out = "Of all processor samples in the game, the most in its own code were in " + join(parts) + ".";
        if (v == "unnamed")
            out += " For a Unity IL2CPP game, running Deeper analysis before recording puts names to these.";
        return out;
    }
    if (id == "memory_reserve")
        return v == "yes" ? "The game " + shows + "reserve a large block of memory and use it gradually (" +
                                size(get(t, "reserved_bytes")) + " reserved, " + size(get(t, "used_bytes")) + " in use)."
                          : "The game does not seem to reserve much more memory than it uses.";
    if (id == "memory_growth") {
        const std::string range = " (" + size(get(t, "start_bytes")) + " to " + size(get(t, "peak_bytes")) + ").";
        if (v == "level") return "Memory use " + verb("stayed", "seemed to stay") + " level while recording" + range;
        if (v == "while_loading") return "Memory rose mostly at the start, which seems to be loading" + range;
        if (v == "steady") return "Memory seems to have kept rising through the recording" + range;
        return "Memory seems to have risen in steps" + range;
    }
    if (id == "memory_reuse")
        return v == "keeps_adding" ? "Repeating the same play, the game seems to keep adding memory rather than reuse it."
                                   : "Repeating the same play, the game seems to reuse its memory rather than keep adding to it.";
    if (id == "allocation_churn")
        return "The game asked Windows for memory about " + whole(get(t, "commit_per_s")) + " times a second and gave it back " +
               whole(get(t, "release_per_s")) + " times a second.";
    if (id == "paging")
        return v == "paging" ? "Memory was moved out and read back while playing (paging)."
                             : "Little memory was moved out and read back while playing.";
    if (id == "gpu_memory") {
        std::string out = "The game used up to " + size(get(t, "peak_bytes")) + " of graphics memory";
        if (t.numbers.count("capacity_bytes")) out += " on a card with " + size(get(t, "capacity_bytes"));
        return out + ".";
    }
    if (id == "streaming") {
        if (v == "streams")
            return "The game " + shows + "keep reading data while you play (streaming): " + size(get(t, "later_bytes")) +
                   " after the first quarter of the recording.";
        if (v == "loads_ahead") return "The game seems to read most of what it needs before play.";
        return "The game read very little while recording.";
    }
    if (id == "loading_technology") {
        if (v == "none_found") return "No special loading technology was found in the files.";
        return (v == "loaded" ? "The game loaded " : "The files carry ") + join(t.names) + ".";
    }
    if (id == "shader_compilation")
        return v == "during_play" ? "New compiled shaders seem to have been stored while playing (" +
                                        size(get(t, "cache_growth_bytes")) + " added to the shader caches)."
                                  : "The shader caches did not grow while playing, so shaders seem to have been ready.";
    if (id == "frames_shown")
        return "The game drew " + whole(get(t, "drawn_fps")) + " frames a second and " + whole(get(t, "shown_fps")) +
               " reached the screen.";
    if (id == "time_to_screen") {
        const std::string latency = t.numbers.count("pc_latency_ms")
            ? "The game reported " + number(std::optional<double>(get(t, "pc_latency_ms")), 1) +
                  " ms from reading input to showing the frame (PC Latency)."
            : "";
        if (!t.numbers.count("until_shown_ms") && !t.numbers.count("gpu_latency_ms")) return latency;
        std::string out = "A frame reached the screen about " + number(std::optional<double>(get(t, "until_shown_ms", get(t, "gpu_latency_ms"))), 1) +
                          " ms after it was handed over";
        if (t.numbers.count("frames_ahead"))
            out += ", about " + number(std::optional<double>(get(t, "frames_ahead")), 1) + " frames of work in between";
        return out + "." + (latency.empty() ? "" : " " + latency);
    }
    if (id == "smoothness")
        return "Animation timing differed from frame timing by " +
               number(std::optional<double>(get(t, "animation_error_ms")), 2) + " ms on average (animation error).";
    if (id == "display_mode") {
        std::string out = "The screen ran at " + std::to_string(static_cast<int>(get(t, "width"))) + " \xC3\x97 " +
                          std::to_string(static_cast<int>(get(t, "height"))) + ", " + whole(get(t, "refresh_hz")) + " Hz";
        if (v == "below_maximum") out += " (it offers up to " + whole(get(t, "max_refresh_hz")) + " Hz)";
        if (t.numbers.count("hdr")) out += get(t, "hdr") > 0 ? ", HDR on" : ", HDR off";
        return out + ".";
    }
    if (id == "middleware")
        return v == "none_found" ? "No known audio, physics, video or scripting library was found."
                                 : (sure ? "The game loaded " : "The files carry ") + join(t.names) + ".";
    if (id == "foreign_code")
        return v == "none_found" ? "No known overlay or capture program was loaded into the game."
                                 : "Code from other programs ran inside the game: " + join(t.names) + ".";
    if (id == "protection") {
        if (v == "encrypted_code")
            return "The program\xE2\x80\x99s code is stored encrypted and unpacked when it starts. Ludoris reads none of it from "
                   "the running game.";
        if (v == "anti_cheat") return "The game has anti-cheat software: " + join(t.names) + ".";
        if (v == "markers") return "The files carry protection markers: " + join(t.names) + ".";
        return "No protection or anti-cheat marker was found.";
    }
    return v;
}

std::string sourceText(const traits::Source& s) {
    switch (s.letter) {
        case 'P': return "Frame records: " + s.what;
        case 'S': return "Sensors: " + s.what;
        case 'T': return "Threads: " + s.what;
        case 'D': return "Screen: " + s.what;
        case 'F': return "Game files: " + s.what;
        case 'G': return "Settings: " + s.what;
        case 'K': return "Detailed trace: " + s.what;
        case 'X': return "Guided experiment: " + experimentLabelOf(s.what);
        default: return s.what;
    }
}

}  // namespace

std::string groupTitle(traits::Group group) {
    switch (group) {
        case traits::Group::Graphics: return "Graphics";
        case traits::Group::Processor: return "Processor and threads";
        case traits::Group::Memory: return "Memory";
        case traits::Group::Loading: return "Loading";
        case traits::Group::Pacing: return "Frame pacing and display";
        case traits::Group::Libraries: return "Libraries";
        case traits::Group::Protection: return "Protection";
    }
    return {};
}

namespace {

// Puts names to the sampled offsets when deeper analysis of that very build of the file wrote them.
void nameFunctions(storage::Store& store, traits::Recording& recording) {
    const auto& samples = recording.observed.cpuSamples;
    if (!samples || samples->functions.empty()) return;
    std::vector<std::uint32_t> addresses;
    for (const auto& f : samples->functions) addresses.push_back(f.rva);
    recording.functionNames = inspection::gamecode::readFunctionNames(store.root().dir(storage::Dir::Cache), samples->codeFile, addresses);
}

}  // namespace

Result<traits::Inputs> traitInputs(storage::Store& store, const GameId& game, const std::optional<BuildId>& build, int* otherBuilds) {
    std::vector<storage::SessionRow> sessions;
    std::optional<BuildId> wanted = build;
    std::optional<std::string> program;
    {
        auto guard = store.lock();
        Connection& db = guard.db();
        LUDORIS_TRY(row, storage::games::get(db, game));
        program = row.value().profile.selectedPath;
        if (!wanted) {
            LUDORIS_TRY(latest, storage::builds::latestForGame(db, game));
            if (latest.value()) wanted = latest.value()->id;
        }
        LUDORIS_TRY(all, storage::sessions::forGame(db, game));
        sessions = std::move(all.value());
    }
    std::sort(sessions.begin(), sessions.end(),
              [](const storage::SessionRow& a, const storage::SessionRow& b) { return a.createdUtc.value < b.createdUtc.value; });

    traits::Inputs in;
    LUDORIS_CHECK(readFiles(store, game, in));
    if (program) {
        const auto request = settingsRequest(store, game, pathFromUtf8(*program), st::currentUserRoots());
        in.settingsNow = settingValues(takeSettingsNow(request));
    }
    for (const auto& s : sessions) {
        if (s.state != CaptureState::Completed || s.origin != SessionOrigin::Local) continue;
        // A recording of another version of the program says nothing certain about this one.
        if (s.buildId && wanted && *s.buildId != *wanted) {
            if (otherBuilds) ++*otherBuilds;
            continue;
        }
        if (!store.readOnly()) (void)analysis::ensureAnalyzed(store, s.id);
        auto guard = store.lock();
        LUDORIS_TRY(recording, readRecording(guard.db(), s));
        nameFunctions(store, recording.value());
        in.recordings.push_back(std::move(recording.value()));
    }
    {
        auto guard = store.lock();
        LUDORIS_TRY(experiments, storage::experiments::forGame(guard.db(), game));
        for (const auto& e : experiments.value()) {
            if (!e.verdict.is_object()) continue;
            in.experiments.push_back({e.question, e.verdict.value("clear", false), e.verdict.value("supports", false)});
        }
    }
    return in;
}

TraitItem explainTrait(const Trait& t) {
    TraitItem item;
    item.id = t.id;
    item.group = t.group;
    item.title = titleOf(t.id);
    item.level = t.level;
    switch (t.level) {
        case Level::Observed: item.confidence = "Observed"; break;
        case Level::Likely: item.confidence = "Likely"; break;
        case Level::Possible: item.confidence = "Possible"; break;
        case Level::Unknown: item.confidence = "Unknown"; break;
    }
    item.text = textOf(t);
    if (!t.against.empty()) item.text += " Another source says otherwise.";
    for (const auto& s : t.sources) {
        auto line = sourceText(s);
        if (std::find(item.evidence.begin(), item.evidence.end(), line) == item.evidence.end()) item.evidence.push_back(std::move(line));
    }
    for (const auto& s : t.against) item.against.push_back(sourceText(s));
    item.experiment = t.experiment;
    item.experimentLabel = experimentLabelOf(t.experiment);
    return item;
}

Result<HowItWorksView> howItWorks(storage::Store& store, const GameId& game, const std::optional<BuildId>& build) {
    HowItWorksView view;
    {
        auto guard = store.lock();
        LUDORIS_TRY(row, storage::games::get(guard.db(), game));
        view.gameName = row.value().profile.displayName;
    }
    LUDORIS_TRY(in, traitInputs(store, game, build, &view.otherBuildRecordings));
    view.recordings = static_cast<int>(in.value().recordings.size());
    for (const auto& t : traits::evaluate(in.value())) view.items.push_back(explainTrait(t));
    return view;
}

Result<std::vector<TraitItem>> sessionTraits(storage::Store& store, const SessionId& session) {
    if (!store.readOnly()) LUDORIS_CHECK(analysis::ensureAnalyzed(store, session));
    traits::Inputs in;
    {
        auto guard = store.lock();
        LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
        LUDORIS_TRY(recording, readRecording(guard.db(), row.value()));
        nameFunctions(store, recording.value());
        in.recordings.push_back(std::move(recording.value()));
    }
    std::vector<TraitItem> out;
    for (const auto& t : traits::evaluate(in)) {
        if (t.level == Level::Unknown) continue;
        const bool fromRecording = std::any_of(t.sources.begin(), t.sources.end(),
                                               [](const traits::Source& s) { return !s.sessionId.empty(); });
        if (fromRecording) out.push_back(explainTrait(t));
    }
    return out;
}

nlohmann::json traitsJson(const std::vector<Trait>& list) {
    const auto sources = [](const std::vector<traits::Source>& from) {
        nlohmann::json out = nlohmann::json::array();
        for (const auto& s : from)
            out.push_back({{"source", std::string(1, s.letter)}, {"what", s.what},
                           {"sessionId", s.sessionId.empty() ? nlohmann::json(nullptr) : nlohmann::json(s.sessionId)},
                           {"ruleId", s.ruleId.empty() ? nlohmann::json(nullptr) : nlohmann::json(s.ruleId)}});
        return out;
    };
    nlohmann::json out = nlohmann::json::array();
    for (const auto& t : list)
        out.push_back({{"id", t.id}, {"group", t.group}, {"value", t.value}, {"numbers", t.numbers}, {"names", t.names},
                       {"confidence", t.level}, {"sources", sources(t.sources)}, {"against", sources(t.against)},
                       {"unknownBecause", t.why ? nlohmann::json(*t.why) : nlohmann::json(nullptr)},
                       {"experiment", t.experiment.empty() ? nlohmann::json(nullptr) : nlohmann::json(t.experiment)}});
    return out;
}

nlohmann::json traitItemsJson(const std::vector<TraitItem>& list) {
    nlohmann::json items = nlohmann::json::array();
    for (const auto& i : list)
        items.push_back({{"id", i.id}, {"group", i.group}, {"title", i.title}, {"confidence", i.level}, {"text", i.text},
                         {"evidence", i.evidence}, {"against", i.against},
                         {"experiment", i.experiment.empty() ? nlohmann::json(nullptr) : nlohmann::json(i.experiment)}});
    return items;
}

nlohmann::json howItWorksJson(const HowItWorksView& view) {
    const nlohmann::json items = traitItemsJson(view.items);
    return nlohmann::json{{"schema", "ludoris.traits/1.0"}, {"traitsVersion", traits::kTraitsVersion}, {"game", view.gameName},
                          {"recordings", view.recordings}, {"otherBuildRecordings", view.otherBuildRecordings}, {"items", items}};
}

}  // namespace ludoris::application
