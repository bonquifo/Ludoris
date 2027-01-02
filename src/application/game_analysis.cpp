#include "game_analysis.h"

#include "../analysis/analysis_version.h"
#include "../analysis/compare/comparison_service.h"
#include "../analysis/compare/run_descriptor.h"
#include "../analysis/observations.h"
#include "../domain/conditions.h"
#include "../inspection/settings/conditions_fill.h"
#include "part_ratings.h"
#include "../analysis/rules/rules_config.h"
#include "../analysis/services/diagnostic_service.h"
#include "../capture/sensors/sensor_metrics.h"
#include "../inspection/inspection_service.h"
#include "../storage/repositories.h"
#include "format.h"
#include "sessions.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numeric>
#include <set>

namespace ludoris::application {
namespace {

namespace sm = capture::sensor_metrics;
namespace game_analysis = analysis::game;

std::optional<double> numberAt(const nlohmann::json& j, const char* key) {
    if (!j.is_object() || !j.contains(key)) return std::nullopt;
    const auto& v = j[key];
    if (v.is_number()) return v.get<double>();
    if (v.is_object() && v.contains("value") && v["value"].is_number()) return v["value"].get<double>();
    return std::nullopt;
}

struct Summary {
    std::int64_t frames = 0;
    double seconds = 0;
    nlohmann::json full, hitches;
};

Result<std::map<std::string, Summary>> summariesOf(storage::Connection& db, const SessionId& id) {
    LUDORIS_TRY(st, db.prepare("SELECT domain, metrics_json FROM summaries WHERE session_id = ? AND selector = ? AND algorithm_version = ? "
                               "ORDER BY domain, id;"));
    st.value().bind(1, id.toString()).bind(2, std::string(storage::kWholeSessionSelector)).bind(3, std::string(analysis::kMetricsVersion));
    std::map<std::string, Summary> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        const auto doc = nlohmann::json::parse(st.value().text(1), nullptr, false);
        if (!doc.is_object()) continue;
        Summary s;
        s.full = doc.value("full", nlohmann::json::object());
        s.hitches = doc.value("hitches", nlohmann::json::object());
        s.seconds = numberAt(s.full, "active_seconds").value_or(0);
        s.frames = s.full.value("counts", nlohmann::json::object()).value("eligible", std::int64_t{0});
        out.emplace(st.value().text(0), std::move(s));
    }
    return out;
}

// The readings of the channels whose metric is `metric`, in one list.
Result<std::vector<double>> readingsOf(storage::Connection& db, std::int64_t sid, const std::string& metric) {
    LUDORIS_TRY(st, db.prepare("SELECT s.value FROM sensor_channels c JOIN sensor_samples s ON s.session_sid = c.session_sid AND "
                               "s.channel_id = c.channel_id WHERE c.session_sid = ? AND c.metric = ? AND s.status = 'ok';"));
    st.value().bind(1, sid).bind(2, metric);
    std::vector<double> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back(st.value().f64(0));
    }
    return out;
}

std::optional<double> p95Of(std::vector<double> values) {
    if (values.empty()) return std::nullopt;
    const auto at = static_cast<std::size_t>(std::ceil(0.95 * static_cast<double>(values.size()))) - 1;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(at), values.end());
    return values[at];
}

Result<game_analysis::Signals> signalsOf(storage::Connection& db, const storage::SessionRow& session) {
    game_analysis::Signals out;
    LUDORIS_TRY(sid, storage::sessions::sid(db, session.id));
    std::optional<HardwareSnapshot> snapshot;
    if (session.snapshotId)
        if (auto s = storage::snapshots::get(db, *session.snapshotId)) snapshot = s.value();

    LUDORIS_TRY(busiest, readingsOf(db, sid.value(), std::string(sm::kBusiestThreadCores)));
    out.busiestThreadP95 = p95Of(std::move(busiest.value()));
    LUDORIS_TRY(cores, readingsOf(db, sid.value(), std::string(sm::kCpuProcessCores)));
    out.gameCoresP95 = p95Of(std::move(cores.value()));
    if (snapshot && snapshot->cpu.logicalProcessors > 0) out.logicalProcessors = snapshot->cpu.logicalProcessors;

    const std::string key = session.adapterKey.value_or("");
    LUDORIS_TRY(vram, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "memory_used_bytes")));
    if (snapshot && !vram.value().empty())
        for (const auto& gpu : snapshot->gpus)
            if (gpu.adapterKey == key && gpu.dedicatedVramBytes.hasValue() && *gpu.dedicatedVramBytes.value > 0)
                out.vramPeakShare = *std::max_element(vram.value().begin(), vram.value().end()) / static_cast<double>(*gpu.dedicatedVramBytes.value);

    LUDORIS_TRY(available, readingsOf(db, sid.value(), std::string(sm::kMemSystemAvailable)));
    if (snapshot && !available.value().empty() && snapshot->memory.installedPhysicalBytes.hasValue() &&
        *snapshot->memory.installedPhysicalBytes.value > 0)
        out.ramAvailableMinShare = *std::min_element(available.value().begin(), available.value().end()) /
                                   static_cast<double>(*snapshot->memory.installedPhysicalBytes.value);

    LUDORIS_TRY(reasons, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "clock_event_reasons")));
    if (!reasons.value().empty()) {
        // Hardware slowdown 0x8, software and hardware thermal 0x20 and 0x40, power brake 0x80 (not the normal power limit).
        out.heatOrHardwareSlowdown = std::any_of(reasons.value().begin(), reasons.value().end(),
                                                 [](double v) { return (static_cast<std::uint64_t>(v) & (0x8 | 0x20 | 0x40 | 0x80)) != 0; });
    }
    return out;
}

// The readings of every channel of one metric, by entity and sample, for figures that need two channels side by side.
Result<std::map<std::pair<std::string, std::int64_t>, double>> perEntity(storage::Connection& db, std::int64_t sid, const std::string& metric) {
    LUDORIS_TRY(st, db.prepare("SELECT c.entity_id, s.seq, s.value FROM sensor_channels c JOIN sensor_samples s ON s.session_sid = c.session_sid "
                               "AND s.channel_id = c.channel_id WHERE c.session_sid = ? AND c.metric = ? AND s.status = 'ok';"));
    st.value().bind(1, sid).bind(2, metric);
    std::map<std::pair<std::string, std::int64_t>, double> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out[{st.value().text(0), st.value().i64(1)}] = st.value().f64(2);
    }
    return out;
}

std::optional<double> meanOf(const std::vector<double>& v) {
    if (v.empty()) return std::nullopt;
    return std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
}
std::optional<double> highestOf(const std::vector<double>& v) {
    return v.empty() ? std::nullopt : std::optional<double>(*std::max_element(v.begin(), v.end()));
}

// GAME_SUMMARY_PLAN: temperatures, power, clocks and memory of one recording. A channel that gave nothing leaves its
// figure absent.
Result<game_analysis::Telemetry> telemetryOf(storage::Connection& db, const storage::SessionRow& session,
                                             const std::vector<std::pair<double, double>>& privateBytes) {
    game_analysis::Telemetry out;
    LUDORIS_TRY(sid, storage::sessions::sid(db, session.id));
    std::optional<HardwareSnapshot> snapshot;
    if (session.snapshotId)
        if (auto s = storage::snapshots::get(db, *session.snapshotId)) snapshot = s.value();
    const std::string key = session.adapterKey.value_or("");

    LUDORIS_TRY(temperature, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "temperature_c")));
    out.gpuTempAvg = meanOf(temperature.value());
    out.gpuTempMax = highestOf(temperature.value());
    LUDORIS_TRY(power, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "power_w")));
    out.gpuPowerAvg = meanOf(power.value());
    out.gpuPowerMax = highestOf(power.value());
    LUDORIS_TRY(reasons, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "clock_event_reasons")));
    if (!reasons.value().empty()) {
        std::int64_t held = 0, hot = 0;
        for (const double v : reasons.value()) {
            const auto bits = static_cast<std::uint64_t>(v);
            if (bits & (0x4 | 0x80)) ++held;        // the power limit, the power brake
            if (bits & (0x20 | 0x40)) ++hot;        // thermal slowdown, software or hardware
        }
        out.heldPowerShare = static_cast<double>(held) / static_cast<double>(reasons.value().size());
        out.heldHeatShare = static_cast<double>(hot) / static_cast<double>(reasons.value().size());
    }
    if (snapshot)
        for (const auto& gpu : snapshot->gpus) {
            if (gpu.adapterKey != key) continue;
            if (gpu.powerLimitWatts.hasValue()) out.gpuPowerLimit = *gpu.powerLimitWatts.value;
            if (gpu.dedicatedVramBytes.hasValue()) out.vramTotalBytes = static_cast<double>(*gpu.dedicatedVramBytes.value);
        }
    LUDORIS_TRY(vram, readingsOf(db, sid.value(), sm::gpuDeviceId(key, "memory_used_bytes")));
    out.vramPeakBytes = highestOf(vram.value());
    LUDORIS_TRY(cpuPower, readingsOf(db, sid.value(), std::string(sm::kCpuPackagePower)));
    out.cpuPowerAvg = meanOf(cpuPower.value());
    out.cpuPowerMax = highestOf(cpuPower.value());

    // Effective clock: the performance Windows reports for a core, times its nominal clock, only while that core was busy.
    if (snapshot && snapshot->cpu.nominalMhz.hasValue()) {
        LUDORIS_TRY(performance, perEntity(db, sid.value(), std::string(sm::kCorePerformance)));
        LUDORIS_TRY(busy, perEntity(db, sid.value(), std::string(sm::kCoreBusy)));
        std::vector<double> clocks;
        for (const auto& [at, percent] : performance.value()) {
            const auto b = busy.value().find(at);
            if (b != busy.value().end() && b->second >= 50.0) clocks.push_back(percent / 100.0 * *snapshot->cpu.nominalMhz.value);
        }
        if (clocks.size() >= 20) {
            const auto at = static_cast<std::size_t>(std::ceil(0.99 * static_cast<double>(clocks.size()))) - 1;
            std::nth_element(clocks.begin(), clocks.begin() + static_cast<std::ptrdiff_t>(at), clocks.end());
            out.cpuClockMaxMhz = clocks[at];
        }
    }
    LUDORIS_TRY(thread, readingsOf(db, sid.value(), std::string(sm::kBusiestThreadCores)));
    if (!thread.value().empty()) {
        auto v = std::move(thread.value());
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        out.busiestThreadMedian = v[v.size() / 2];
    }
    for (const auto& [at, bytes] : privateBytes) {
        if (!out.gameMemoryLowBytes || bytes < *out.gameMemoryLowBytes) out.gameMemoryLowBytes = bytes;
        if (!out.gameMemoryHighBytes || bytes > *out.gameMemoryHighBytes) out.gameMemoryHighBytes = bytes;
    }
    return out;
}

// GAME_SUMMARY_PLAN §6: what the recording's own hardware snapshot and channels say about each part against its rating.
Result<std::vector<game_analysis::HardwareCheck>> ratingsOf(storage::Connection& db, const storage::SessionRow& session,
                                                            game_analysis::Telemetry& telemetry,
                                                            const analysis::Observations& observed, const std::string& gameDrive) {
    std::optional<HardwareSnapshot> snapshot;
    if (session.snapshotId)
        if (auto s = storage::snapshots::get(db, *session.snapshotId)) snapshot = s.value();
    const std::string key = session.adapterKey.value_or("");
    game_analysis::RatingInputs in;
    if (snapshot) {
        const auto rated = ratingsOfSnapshot(*snapshot, key, gameDrive);
        in = rated.inputs;
        if (rated.processor.spec && rated.processor.spec->ratedPowerW)
            telemetry.cpuRatedPowerW = static_cast<double>(*rated.processor.spec->ratedPowerW);
    }
    if (!observed.displays.empty() && observed.displays.back().refreshHz > 0) {
        in.refreshHz = observed.displays.back().refreshHz;
        in.maxRefreshHz = observed.displays.back().maxRefreshHz;
    }
    if (!snapshot) return game_analysis::checkRatings(in);
    in.cpuClockMaxMhz = telemetry.cpuClockMaxMhz;

    // The link slows when the card is idle, so only the readings taken while it was busy count.
    {
        LUDORIS_TRY(sid, storage::sessions::sid(db, session.id));
        LUDORIS_TRY(load, perEntity(db, sid.value(), sm::gpuDeviceId(key, "utilization_percent")));
        LUDORIS_TRY(generation, perEntity(db, sid.value(), sm::gpuDeviceId(key, "pcie_gen")));
        LUDORIS_TRY(width, perEntity(db, sid.value(), sm::gpuDeviceId(key, "pcie_width")));
        game_analysis::Link best;
        int busy = 0;
        for (const auto& [at, percent] : load.value()) {
            const auto g = generation.value().find(at);
            const auto w = width.value().find(at);
            if (percent < 50.0 || g == generation.value().end() || w == width.value().end()) continue;
            ++busy;
            best.generation = std::max(best.generation, static_cast<int>(g->second));
            best.width = std::max(best.width, static_cast<int>(w->second));
        }
        if (busy >= 5) in.gpuUnderLoad = best;
    }
    return game_analysis::checkRatings(in);
}

// What one finished recording measured. A recording never changes once it is finished, so it is read once while
// Ludoris runs; whether the player leaves it out is read every time.
Result<game_analysis::RecordingFacts> factsOf(storage::Store& store, const storage::SessionRow& session, const std::string& gameDrive) {
    static std::mutex mutex;
    static std::map<std::string, game_analysis::RecordingFacts> cache;
    const std::string key = session.id.toString() + "|" + std::string(analysis::kMetricsVersion) + "|" + analysis::kRulesVersion + "|" +
                            analysis::kModelVersion;
    {
        const std::lock_guard lock(mutex);
        if (const auto found = cache.find(key); found != cache.end()) return found->second;
    }

    game_analysis::RecordingFacts out;
    out.sessionId = session.id.toString();
    out.startUtc = session.startUtc ? session.startUtc->value : 0;
    out.imported = session.origin == SessionOrigin::Imported;
    out.detailed = session.kind == SessionKind::Detailed;

    if (!out.imported) {
        auto findings = analysis::DiagnosticService(store).findings(session.id);
        auto guard = store.lock();
        auto& db = guard.db();
        auto run = analysis::loadRunDescriptor(db, session.id);
        if (!run) {
            if (run.error().code != ErrorCode::InvalidState) return run.error();
            return out;                       // nothing was analysable: no frames
        }
        out.fields = run.value().fields;
        LUDORIS_TRY(summaries, summariesOf(db, session.id));
        const Summary* primary = nullptr;
        for (const char* domain : {"app_frame", "app_present", "displayed"})
            if (const auto found = summaries.value().find(domain); found != summaries.value().end()) {
                primary = &found->second;
                break;
            }
        if (primary) {
            out.frames = primary->frames;
            out.activeSeconds = primary->seconds;
            const auto histogram = primary->full.value("histogram", nlohmann::json::object());
            if (histogram.contains("counts")) out.histogram = histogram.at("counts").get<std::vector<std::int64_t>>();
            out.overflowCount = histogram.value("overflow_count", std::int64_t{0});
            out.overflowDurationMs = histogram.value("overflow_duration_ms", 0.0);
            if (primary->hitches.contains("events") && primary->hitches["events"].is_array()) {
                out.stutters = static_cast<std::int64_t>(primary->hitches["events"].size());
                double stalled = 0;
                for (const auto& event : primary->hitches["events"]) {
                    if (const auto start = numberAt(event, "start_ns")) out.stutterSeconds.push_back(*start / 1e9);
                    if (const auto peak = numberAt(event, "peak_ms"); peak && (!out.longestStallMs || *peak > *out.longestStallMs))
                        out.longestStallMs = *peak;
                    if (!event.contains("evidence") || !event["evidence"].is_array()) continue;
                    for (const auto& frame : event["evidence"]) stalled += numberAt(frame, "duration_ms").value_or(0) / 1000.0;
                }
                out.stallSeconds = stalled;
            }
        }
        if (const auto shown = summaries.value().find("displayed"); shown != summaries.value().end() && primary != &shown->second) {
            out.shownFrames = shown->second.frames;
            out.shownSeconds = shown->second.seconds;
        }
        if (findings && findings.value().is_array()) {
            for (const auto& f : findings.value()) {
                if (!f.is_object()) continue;
                out.rules.push_back({f.value("ruleId", ""), f.value("title", ""), f.value("state", ""), f.value("classification", ""),
                                     f.value("confidence", ""), f.value("severity", ""), f.value("plain", ""), f.value("coverage", 0.0)});
            }
            out.pace = paceFrom(findings.value()).by;
        }
        LUDORIS_TRY(model, analysis::loadModel(db, session.id));
        out.model = std::move(model.value());
        LUDORIS_TRY(signals, signalsOf(db, session));
        out.measured = signals.value();
        TestConditions conditions;
        try {
            if (!session.conditions.empty()) from_json(session.conditions, conditions);
        } catch (const std::exception&) {
            conditions = {};                   // unreadable conditions state no cap
        }
        if (conditions.capMode == CapMode::Capped && conditions.fpsCap.value) {
            out.capFps = static_cast<double>(*conditions.fpsCap.value);
            namespace st = inspection::settings;
            out.capSource = conditions.fpsCap.detail == st::kFromNvidiaProfile   ? "driver_profile"
                            : conditions.fpsCap.detail == st::kFromGameSettings  ? "game_settings"
                                                                                 : "player";
        }
        if (conditions.vsync.value == OnOffUnknown::On) out.vsyncOn = true;
        LUDORIS_TRY(observed, analysis::loadObservations(db, session.id, std::nullopt));
        out.shaderCacheGrowth = observed.value().shaderCacheBytesGrown;
        if (!observed.value().displays.empty() && observed.value().displays.back().refreshHz > 0)
            out.refreshHz = observed.value().displays.back().refreshHz;
        LUDORIS_TRY(sid, storage::sessions::sid(db, session.id));
        LUDORIS_TRY(memory, db.prepare("SELECT s.end_ns, s.value FROM sensor_channels c JOIN sensor_samples s ON s.session_sid = c.session_sid "
                                       "AND s.channel_id = c.channel_id WHERE c.session_sid = ? AND c.metric = ? AND s.status = 'ok' "
                                       "ORDER BY s.end_ns;"));
        memory.value().bind(1, sid.value()).bind(2, std::string(sm::kMemProcessPrivate));
        for (;;) {
            LUDORIS_TRY(row, memory.value().step());
            if (!row.value()) break;
            out.privateBytes.emplace_back(static_cast<double>(memory.value().i64(0)) / 1e9, memory.value().f64(1));
        }
        LUDORIS_TRY(telemetry, telemetryOf(db, session, out.privateBytes));
        out.telemetry = telemetry.value();
        LUDORIS_TRY(checks, ratingsOf(db, session, out.telemetry, observed.value(), gameDrive));
        out.hardware = std::move(checks.value());
        if (out.shownFrames && out.shownSeconds && *out.shownSeconds > 0 && out.frames > 0 && out.activeSeconds > 0)
            out.measured.shownShare = (static_cast<double>(*out.shownFrames) / *out.shownSeconds) /
                                     (static_cast<double>(out.frames) / out.activeSeconds);
    }
    const std::lock_guard lock(mutex);
    cache.insert_or_assign(key, out);
    return out;
}

std::string setupName(const game_analysis::Setup& setup) {
    namespace f = analysis::field;
    const auto at = [&](const char* name) {
        const auto found = setup.fields.find(name);
        return found == setup.fields.end() ? std::string() : found->second;
    };
    std::string out;
    const auto add = [&](std::string text) {
        if (text.empty()) return;
        if (text.front() >= 'a' && text.front() <= 'z') text.front() = static_cast<char>(text.front() - 'a' + 'A');
        out += (out.empty() ? "" : kDot) + text;
    };
    const std::string resolution = at(f::kResolution);
    if (const auto x = resolution.find('x'); x != std::string::npos)
        add(resolutionText(std::atoi(resolution.c_str()), std::atoi(resolution.c_str() + x + 1)));
    add(at(f::kQualityPreset));
    if (const std::string upscaler = at(f::kUpscaler); !upscaler.empty()) {
        const auto mode = parseEnum<UpscalerMode>(upscaler);
        add(mode ? upscalerName(*mode) : "upscaler " + upscaler);
    }
    if (const std::string cap = at(f::kFrameCap); !cap.empty()) add(cap == "uncapped" ? "no frame cap" : cap);
    // The name shows what the recordings that state their settings agree on, so it says when others state none.
    if (const auto unstated = static_cast<std::size_t>(setup.unstated); unstated > 0)
        add(unstated == setup.sessions.size()
                ? std::string("settings not stated")
                : "settings not stated in " + std::to_string(unstated) + " of " + std::to_string(setup.sessions.size()) + " recordings");
    if (setup.detailed) add("detailed recordings");
    return out;
}

}  // namespace

const GameRecording* GameAnalysisView::find(const std::string& sessionId) const {
    for (const auto& r : recordings)
        if (r.id.toString() == sessionId) return &r;
    return nullptr;
}

Result<GameAnalysisView> loadGameAnalysis(storage::Store& store, const GameId& game, const Now& now,
                                          const game_analysis::SetupChoice& choice, const AnalysisProgress& progress) {
    GameAnalysisView view;
    view.game = game;
    std::vector<storage::SessionRow> rows;
    std::set<std::string> leftOut;
    std::string gameDrive;                     // "D:", when the game's path was kept
    {
        auto guard = store.lock();
        LUDORIS_TRY(profile, storage::games::get(guard.db(), game));
        view.gameName = profile.value().profile.displayName;
        if (const auto& path = profile.value().profile.selectedPath; path && path->size() >= 2 && (*path)[1] == ':')
            gameDrive = std::string{static_cast<char>(std::toupper(static_cast<unsigned char>((*path)[0]))), ':'};
        LUDORIS_TRY(all, storage::sessions::forGame(guard.db(), game));
        for (auto& s : all.value())
            if (s.state == CaptureState::Completed) rows.push_back(std::move(s));
        LUDORIS_TRY(excluded, storage::sessions::excludedForGame(guard.db(), game));
        leftOut.insert(excluded.value().begin(), excluded.value().end());
    }
    std::sort(rows.begin(), rows.end(), [](const storage::SessionRow& a, const storage::SessionRow& b) {
        return (a.startUtc ? a.startUtc->value : 0) > (b.startUtc ? b.startUtc->value : 0);
    });

    std::vector<game_analysis::RecordingFacts> facts;
    int done = 0;
    for (const auto& s : rows) {
        if (progress) progress(done++, static_cast<int>(rows.size()));
        // A recording that cannot be analysed (no frames, for example) is listed as left out.
        if (s.origin == SessionOrigin::Local && !store.readOnly()) (void)analysis::ensureAnalyzed(store, s.id);
        LUDORIS_TRY(one, factsOf(store, s, gameDrive));
        one.value().leftOutByPlayer = leftOut.count(s.id.toString()) > 0;
        facts.push_back(std::move(one.value()));

        GameRecording r;
        r.id = s.id;
        r.title = runTitle(storedConditions(s.conditions), s.label);
        r.startUtc = s.startUtc ? s.startUtc->value : 0;
        r.when = r.startUtc ? day(UtcMicros(r.startUtc), now.utc, now.offsetMinutes) : std::string(kDash);
        r.length = duration(s.activeDurationNs);
        r.imported = s.origin == SessionOrigin::Imported;
        r.leftOut = leftOut.count(s.id.toString()) > 0;
        r.detailed = s.kind == SessionKind::Detailed;
        view.recordings.push_back(std::move(r));
    }
    game_analysis::GameContext context;
    {
        inspection::InspectionService inspector(store);
        if (auto latest = inspector.latest(game); latest && latest.value() && latest.value()->record.status != InspectionStatus::Failed) {
            const auto& found = latest.value()->record.facts;
            if (const auto it = found.find("engine"); it != found.end() && it->is_object()) context.engine = it->value("engine", "");
            for (const auto& e : latest.value()->evidence)
                context.pipelineCache = context.pipelineCache || e.ruleId == "engine.unreal.pipeline_cache";
        }
    }
    view.result = game_analysis::analyzeGame(std::move(facts), choice, {}, context);
    for (const auto& setup : view.result.setups) view.setupNames.push_back(setupName(setup));
    return view;
}

void analyzePending(storage::Store& store, storage::Store& reader, const GameId& game) {
    std::vector<SessionId> pending;
    {
        auto guard = reader.lock();
        const auto rows = storage::sessions::forGame(guard.db(), game);
        if (!rows) return;   // the load that follows reports what is wrong
        for (const auto& s : rows.value())
            if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local) pending.push_back(s.id);
    }
    for (const auto& id : pending) (void)analysis::ensureAnalyzed(store, id, &reader);
}

Result<std::string> gameStamp(storage::Store& store, const GameId& game, const Now& now) {
    // One line of text per row of everything a game's pages are made from.
    static constexpr const char* kQueries[] = {
        "SELECT display_name || '|' || ifnull(selected_path, '') || '|' || availability_status || '|' || updated_utc FROM games "
        "WHERE id = ?1;",
        "SELECT id || '|' || state || '|' || updated_utc || '|' || completeness || '|' || ifnull(label, '') || '|' || conditions_json "
        "FROM sessions WHERE game_id = ?1 ORDER BY sid;",
        "SELECT count(*) || '|' || ifnull(max(f.created_utc), 0) || '|' || ifnull(max(f.rule_version), '') FROM findings f "
        "JOIN sessions s ON s.id = f.session_id WHERE s.game_id = ?1;",
        "SELECT count(*) FROM session_facts f JOIN sessions s ON s.id = f.session_id WHERE s.game_id = ?1;",
        "SELECT id || '|' || ifnull(candidate_session_id, '') || '|' || ifnull(verdict_json, '') FROM experiments "
        "WHERE game_id = ?1 ORDER BY id;",
        "SELECT i.id || '|' || i.status FROM inspections i JOIN game_builds b ON b.id = i.build_id WHERE b.game_id = ?1 ORDER BY i.id;",
    };
    constexpr std::int64_t kDayUs = 86'400LL * 1'000'000LL;
    std::string out = std::to_string((now.utc.value + now.offsetMinutes * 60LL * 1'000'000LL) / kDayUs);
    auto guard = store.lock();
    for (const char* query : kQueries) {
        LUDORIS_TRY(st, guard.db().prepare(query));
        st.value().bind(1, game.toString());
        out += '\n';
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            out += st.value().text(0);
            out += ';';
        }
    }
    LUDORIS_TRY(excluded, storage::sessions::excludedForGame(guard.db(), game));
    for (const auto& id : excluded.value()) out += id + ';';
    return out;
}

Result<std::optional<game_analysis::Numbers>> currentSetupNumbers(storage::Connection& db, const GameId& game) {
    LUDORIS_TRY(sessions, storage::sessions::forGame(db, game));
    LUDORIS_TRY(excluded, storage::sessions::excludedForGame(db, game));
    const std::set<std::string> leftOut(excluded.value().begin(), excluded.value().end());
    std::vector<game_analysis::RecordingFacts> facts;
    for (const auto& s : sessions.value()) {
        if (s.state != CaptureState::Completed || s.origin != SessionOrigin::Local || leftOut.count(s.id.toString())) continue;
        game_analysis::RecordingFacts one;
        one.sessionId = s.id.toString();
        one.startUtc = s.startUtc ? s.startUtc->value : 0;
        one.detailed = s.kind == SessionKind::Detailed;
        LUDORIS_TRY(summaries, summariesOf(db, s.id));
        const Summary* primary = nullptr;
        for (const char* domain : {"app_frame", "app_present", "displayed"})
            if (const auto found = summaries.value().find(domain); found != summaries.value().end()) {
                primary = &found->second;
                break;
            }
        if (!primary) continue;
        auto run = analysis::loadRunDescriptor(db, s.id);
        if (!run) {
            if (run.error().code != ErrorCode::InvalidState) return run.error();
            continue;
        }
        one.fields = run.value().fields;
        one.frames = primary->frames;
        one.activeSeconds = primary->seconds;
        const auto histogram = primary->full.value("histogram", nlohmann::json::object());
        if (histogram.contains("counts")) one.histogram = histogram.at("counts").get<std::vector<std::int64_t>>();
        one.overflowCount = histogram.value("overflow_count", std::int64_t{0});
        one.overflowDurationMs = histogram.value("overflow_duration_ms", 0.0);
        if (const auto shown = summaries.value().find("displayed"); shown != summaries.value().end() && primary != &shown->second) {
            one.shownFrames = shown->second.frames;
            one.shownSeconds = shown->second.seconds;
        }
        facts.push_back(std::move(one));
    }
    if (facts.empty()) return std::optional<game_analysis::Numbers>{};
    const auto result = game_analysis::analyzeGame(std::move(facts));
    if (result.numbers.recordings == 0) return std::optional<game_analysis::Numbers>{};
    return std::optional<game_analysis::Numbers>(result.numbers);
}

Result<FlowView> loadGameFlow(storage::Store& store, const GameId& game, const Now& now, const game_analysis::SetupChoice& choice) {
    LUDORIS_TRY(view, loadGameAnalysis(store, game, now, choice));
    const auto& result = view.value().result;
    std::vector<SessionId> ids;
    for (const auto& text : result.sessions)
        if (const auto* r = view.value().find(text)) ids.push_back(r->id);
    // Reading every frame of every recording takes many seconds, so the last few results are remembered.
    static std::mutex mutex;
    static std::map<std::string, FlowView> cache;
    LUDORIS_TRY(stamp, gameStamp(store, game, now));
    std::string key = stamp.value();
    for (const auto& id : ids) key += '|' + id.toString();
    std::optional<FlowView> kept;
    {
        const std::lock_guard lock(mutex);
        if (const auto found = cache.find(key); found != cache.end()) kept = found->second;
    }
    Result<FlowView> flow = kept ? Result<FlowView>(std::move(*kept)) : loadPooledFlow(store, ids);
    if (!flow) return flow;
    if (!kept) {
        const std::lock_guard lock(mutex);
        if (cache.size() >= 8) cache.clear();
        cache.emplace(std::move(key), flow.value());
    }
    FlowView& out = flow.value();
    out.judged = result.summary.available;
    out.states = result.summary.parts;

    for (const auto& rule : result.rules) {
        if (rule.status != game_analysis::RuleStatus::Recurring && rule.status != game_analysis::RuleStatus::Occasional) continue;
        const std::string text = rule.title + ", in " + std::to_string(rule.triggered) + " of " + std::to_string(rule.total);
        for (const auto& part : partsOfRule(rule.ruleId))
            out.marks.push_back({part, rule.ruleId, {}, rule.severity, rule.confidence, text, rule.triggered, rule.total});
    }
    out.paceBy = result.paceCount > 0 ? result.paceBy : "not_determined";
    if (result.paceCount > 0) {
        const std::string what = result.paceBy == "gpu"   ? "The graphics card set the pace"
                                 : result.paceBy == "cpu" ? "The processor set the pace"
                                                          : "A frame cap or vertical sync set the pace";
        out.paceText = what + " in " + std::to_string(result.paceCount) + " of " + std::to_string(result.paceTotal);
    } else {
        out.paceText = "What set the pace could not be determined";
    }
    return flow;
}

Status setIncludedInAnalysis(storage::Store& store, const SessionId& session, bool included) {
    auto guard = store.lock();
    LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
    (void)row;
    return storage::sessions::setExcluded(guard.db(), session, !included);
}

namespace {

nlohmann::json summaryJson(const game_analysis::GameSummary& s) {
    const auto optional = [](const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); };
    if (!s.available) return {{"available", false}};
    nlohmann::json parts = nlohmann::json::array();
    for (const auto& p : s.parts) {
        static constexpr const char* kKinds[] = {"bottleneck", "weak_link", "below_rating", "watch", "sets_the_pace"};
        parts.push_back({{"part", p.part}, {"state", kKinds[static_cast<int>(p.kind)]}, {"text", p.text}});
    }
    nlohmann::json hardware = nlohmann::json::array();
    for (const auto& h : s.hardware) {
        static constexpr const char* kStates[] = {"at_rating", "below", "unknown"};
        hardware.push_back({{"id", h.id}, {"part", h.part}, {"state", kStates[static_cast<int>(h.state)]}, {"text", h.text}, {"advice", h.advice}});
    }
    return {{"available", true},
            {"headline", s.headline},
            {"split", {{"gpu", s.shares.gpu}, {"cpu", s.shares.cpu}, {"cap", s.shares.cap}, {"none", s.shares.none}}},
            {"label", s.label},
            {"grade", s.grade},
            {"goal", {{"fps", optional(s.goal.fps)}, {"source", s.goal.source}, {"againstShown", s.goal.againstShown}, {"note", s.goal.note}}},
            {"goalHeldShare", optional(s.goalHeldShare)},
            {"meetsGoal", s.meetsGoal ? nlohmann::json(*s.meetsGoal) : nlohmann::json(nullptr)},
            {"renderedFps", optional(s.renderedFps)},
            {"shownFps", optional(s.shownFps)},
            {"onePercentLowFps", optional(s.onePercentLowFps)},
            {"steadyFps", optional(s.steadyFps)},
            {"hitchesPerHour", optional(s.hitchesPerHour)},
            {"stallShare", optional(s.stallShare)},
            {"longestStallMs", optional(s.longestStallMs)},
            {"frameGeneration", s.frameGeneration},
            {"ceilings", {{"delivered", optional(s.ceilings.delivered)}, {"gpu", optional(s.ceilings.gpu)}, {"gpuAtLeast", s.ceilings.gpuAtLeast},
                          {"cpuLow", optional(s.ceilings.cpuLow)}, {"cpuHigh", optional(s.ceilings.cpuHigh)},
                          {"efficiency", optional(s.ceilings.efficiency)}}},
            {"parts", parts},
            {"hardware", hardware},
            {"explanation", s.explanation},
            {"howItRuns", s.howItRuns},
            {"canDo", s.canDo},
            {"uses", s.uses},
            {"temperature", s.temperature},
            {"yourHardware", s.yourHardware},
            {"holdsBack", s.holdsBack},
            {"worksWell", s.worksWell},
            {"worthTrying", s.worthTrying},
            {"howSure", s.howSure}};
}

}  // namespace

void to_json(nlohmann::json& j, const GameAnalysisView& view) {
    const auto optional = [](const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); };
    const auto numbers = [&](const game_analysis::Numbers& n) {
        return nlohmann::json{{"recordings", n.recordings},
                              {"seconds", n.seconds},
                              {"frames", n.frames},
                              {"avgFps", optional(n.avgFps)},
                              {"onePercentLowFps", optional(n.onePercentLowFps)},
                              {"p50Ms", optional(n.p50Ms)},
                              {"p95Ms", optional(n.p95Ms)},
                              {"p99Ms", optional(n.p99Ms)},
                              {"shownFps", optional(n.shownFps)},
                              {"stuttersPerHour", optional(n.stuttersPerHour)},
                              {"stallShare", optional(n.stallShare)},
                              {"longestStallMs", optional(n.longestStallMs)},
                              {"avgFpsRange", {optional(n.lowestAvgFps), optional(n.highestAvgFps)}},
                              {"onePercentLowRange", {optional(n.lowestLowFps), optional(n.highestLowFps)}}};
    };
    const auto items = [](const std::vector<game_analysis::Item>& list) {
        nlohmann::json out = nlohmann::json::array();
        for (const auto& i : list)
            out.push_back({{"id", i.id}, {"text", i.text}, {"sessions", i.sessions}, {"rules", i.rules}, {"metrics", i.metrics}});
        return out;
    };
    const auto& a = view.result;
    nlohmann::json setups = nlohmann::json::array();
    for (std::size_t i = 0; i < a.setups.size(); ++i) {
        const auto& s = a.setups[i];
        nlohmann::json differences = nlohmann::json::array();
        for (const auto& d : s.differences)
            differences.push_back({{"field", game_analysis::fieldTitle(d.field)}, {"current", d.current}, {"other", d.other}});
        setups.push_back({{"index", i},
                          {"name", i < view.setupNames.size() ? view.setupNames[i] : std::string()},
                          {"current", static_cast<int>(i) == a.currentSetup},
                          {"sessions", s.sessions},
                          {"differences", differences},
                          {"numbers", numbers(s.numbers)}});
    }
    nlohmann::json rules = nlohmann::json::array();
    for (const auto& r : a.rules)
        rules.push_back({{"rule", r.ruleId}, {"title", r.title}, {"status", game_analysis::ruleStatusName(r.status)},
                         {"triggered", r.triggered}, {"evaluated", r.evaluated}, {"total", r.total}, {"share", r.share},
                         {"confidence", r.confidence}, {"severity", r.severity}, {"clearestSession", r.clearestSession}});
    nlohmann::json trend = nlohmann::json::array();
    for (const auto& t : a.trend) {
        nlohmann::json changed = nlohmann::json::array();
        for (const auto& name : t.changed) changed.push_back(game_analysis::fieldTitle(name));
        trend.push_back({{"session", t.sessionId}, {"startUtc", t.startUtc}, {"avgFps", optional(t.avgFps)},
                         {"onePercentLowFps", optional(t.onePercentLowFps)}, {"changed", changed}, {"setup", t.setup}});
    }
    nlohmann::json leftOut = nlohmann::json::array();
    for (const auto& l : a.leftOut) leftOut.push_back({{"session", l.sessionId}, {"reason", l.reason}});
    j = {{"version", a.version},
         {"game", view.game},
         {"name", view.gameName},
         {"shownSetup", a.shown ? nlohmann::json(*a.shown) : nlohmann::json("all")},
         {"verdict", a.verdict},
         {"patterns", a.patterns},
         {"numbers", numbers(a.numbers)},
         {"rules", rules},
         {"weaknesses", items(a.weaknesses)},
         {"strengths", items(a.strengths)},
         {"strengthsNote", a.strengthsNote},
         {"pace", {{"by", a.paceBy}, {"count", a.paceCount}, {"of", a.paceTotal}}},
         {"whatChanged", a.whatChanged},
         {"openQuestion", a.openQuestion},
         {"setups", setups},
         {"trend", trend},
         {"leftOut", leftOut},
         {"otherPcs", a.otherPcs},
         {"method", a.method},
         {"summary", summaryJson(a.summary)}};
}

}  // namespace ludoris::application
