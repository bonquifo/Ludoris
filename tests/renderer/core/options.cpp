#include "options.h"

#include "renderer_limits.h"
#include "platform/text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace ludoris::renderer {

namespace {

Error invalid(std::string message, std::string detail = {}) {
    return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, std::move(message), std::move(detail));
}

const std::set<std::string_view> kFlags = {"list-adapters", "print-adapter-only", "help", "borderless", "thread-names", "wake-chain"};
const std::set<std::string_view> kValued = {
    "adapter-luid", "adapter-index", "adapter-vendor", "width",       "height",     "render-scale", "present-interval",
    "cap-fps",      "duration-s",    "seed",           "gpu-load",    "cpu-work-ms", "worker-threads", "worker-load-ms",
    "io-dir",       "io-burst",      "hitch",          "alloc",       "scenario",   "ground-truth",    "load-dll",  "runtime-shaders"};

bool validName(const std::string& n) {
    if (n.empty() || n.size() > limits::kMaxNameLength) return false;
    return std::all_of(n.begin(), n.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-' || c == '.'; });
}

int roundInt(double v) { return static_cast<int>(std::llround(v)); }

// The per-phase knobs, shared by the CLI and the scenario so both clamp identically.
struct Clamped {
    static std::int64_t gpuLoad(std::int64_t v, Notes& n) { return clampNotedInt(v, 0, limits::kMaxGpuLoad, "gpu-load", n); }
    static double cpuWorkMs(double v, Notes& n) { return clampNoted(v, 0.0, limits::kMaxCpuWorkMs, "cpu-work-ms", n); }
    static int workerThreads(std::int64_t v, Notes& n) {
        return static_cast<int>(clampNotedInt(v, 0, limits::kMaxWorkerThreads, "worker-threads", n));
    }
    static double workerLoadMs(double v, Notes& n) { return clampNoted(v, 0.0, limits::kWorkerTickMs, "worker-load-ms", n); }
    static double capFps(double v, Notes& n) {
        if (v <= 0) return clampNoted(v, 0.0, limits::kMaxCapFps, "cap-fps", n);  // 0 (or negative, clamped to 0) = uncapped
        return clampNoted(v, 1.0, limits::kMaxCapFps, "cap-fps", n);
    }
    static int presentInterval(std::int64_t v, Notes& n) {
        return static_cast<int>(clampNotedInt(v, 0, 1, "present-interval", n));
    }
    static double renderScale(double v, Notes& n) {
        return clampNoted(v, limits::kMinRenderScale, limits::kMaxRenderScale, "render-scale", n);
    }
};

Result<std::string> readScenarioText(const std::string& value) {
    std::string_view v = value;
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
    if (!v.empty() && v.front() == '{') return std::string(v);
    std::ifstream in(pathFromUtf8(value), std::ios::binary);
    if (!in) return invalid("cannot open scenario file", value);
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (text.size() > limits::kMaxScenarioBytes) return invalid("scenario file too large", value);
    return text;
}

}  // namespace

const Phase& RunPlan::phaseAt(double tS) const { return phases[phaseIndexAt(tS)]; }

std::size_t RunPlan::phaseIndexAt(double tS) const {
    for (std::size_t i = 0; i < phases.size(); ++i)
        if (tS < phases[i].endS) return i;
    return phases.size() - 1;
}

std::uint32_t RunPlan::fixtureMb() const {
    std::uint32_t m = 0;
    for (const auto& b : bursts) m = std::max(m, b.mb);
    return m;
}

// ---- Scenario -----------------------------------------------------------------------------------------------------

Result<Scenario> parseScenarioJson(std::string_view text, Notes& notes) {
    using nlohmann::json;
    if (text.size() > limits::kMaxScenarioBytes) return invalid("scenario too large");
    json doc = json::parse(text.begin(), text.end(), nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) return invalid("scenario is not a valid JSON object");

    static const std::set<std::string> topKeys = {"schema", "phases"};
    for (auto it = doc.begin(); it != doc.end(); ++it)
        if (!topKeys.count(it.key())) return invalid("unknown scenario key", it.key());
    if (!doc.contains("schema") || !doc["schema"].is_string() || doc["schema"].get<std::string>() != kScenarioSchema)
        return invalid(std::string("scenario schema must be ") + kScenarioSchema);
    if (!doc.contains("phases") || !doc["phases"].is_array() || doc["phases"].empty())
        return invalid("scenario needs a non-empty \"phases\" array");

    static const std::set<std::string> phaseKeys = {"name",          "duration_s",      "gpu_load",       "cpu_work_ms",
                                                    "worker_threads", "worker_load_ms", "cap_fps",        "present_interval",
                                                    "render_scale",  "alloc",           "hitches",        "io_bursts"};
    Scenario sc;
    std::size_t index = 0;
    for (const auto& p : doc["phases"]) {
        if (sc.phases.size() >= limits::kMaxPhases) {
            notes.push_back("scenario phases truncated to " + std::to_string(limits::kMaxPhases));
            break;
        }
        if (!p.is_object()) return invalid("each phase must be an object");
        for (auto it = p.begin(); it != p.end(); ++it)
            if (!phaseKeys.count(it.key())) return invalid("unknown phase key", it.key());

        Scenario::PhaseSpec ph;
        ph.name = "phase" + std::to_string(index++);
        if (p.contains("name")) {
            if (!p["name"].is_string()) return invalid("phase name must be a string");
            ph.name = p["name"].get<std::string>();
            if (!validName(ph.name)) return invalid("phase name must be 1-32 chars of [A-Za-z0-9_.-]", ph.name);
        }
        if (!p.contains("duration_s") || !p["duration_s"].is_number()) return invalid("phase needs a numeric duration_s", ph.name);
        ph.durationS = clampNoted(p["duration_s"].get<double>(), limits::kMinPhaseDurationS, limits::kMaxDurationS, "phase duration_s", notes);

        const auto number = [&](const char* key) -> Result<std::optional<double>> {
            if (!p.contains(key)) return std::optional<double>{};
            if (!p[key].is_number()) return invalid(std::string("phase field must be numeric: ") + key, ph.name);
            return std::optional<double>{p[key].get<double>()};
        };
        LUDORIS_TRY(gpu, number("gpu_load"));
        if (gpu.value()) ph.gpuLoad = Clamped::gpuLoad(static_cast<std::int64_t>(std::llround(*gpu.value())), notes);
        LUDORIS_TRY(cpu, number("cpu_work_ms"));
        if (cpu.value()) ph.cpuWorkMs = Clamped::cpuWorkMs(*cpu.value(), notes);
        LUDORIS_TRY(wt, number("worker_threads"));
        if (wt.value()) ph.workerThreads = Clamped::workerThreads(static_cast<std::int64_t>(std::llround(*wt.value())), notes);
        LUDORIS_TRY(wl, number("worker_load_ms"));
        if (wl.value()) ph.workerLoadMs = Clamped::workerLoadMs(*wl.value(), notes);
        LUDORIS_TRY(cap, number("cap_fps"));
        if (cap.value()) ph.capFps = Clamped::capFps(*cap.value(), notes);
        LUDORIS_TRY(pi, number("present_interval"));
        if (pi.value()) ph.presentInterval = Clamped::presentInterval(static_cast<std::int64_t>(std::llround(*pi.value())), notes);
        LUDORIS_TRY(rs, number("render_scale"));
        if (rs.value()) ph.renderScale = Clamped::renderScale(*rs.value(), notes);

        if (p.contains("alloc")) {
            if (!p["alloc"].is_string()) return invalid("phase alloc must be a string", ph.name);
            LUDORIS_TRY(a, parseAllocSpec(p["alloc"].get<std::string>(), notes));
            ph.alloc = a.value();
        }
        if (p.contains("hitches")) {
            if (!p["hitches"].is_array()) return invalid("phase hitches must be an array", ph.name);
            for (const auto& h : p["hitches"]) {
                if (!h.is_object() || !h.contains("t_s") || !h.contains("ms") || !h["t_s"].is_number() || !h["ms"].is_number() || h.size() != 2)
                    return invalid("hitch needs exactly numeric t_s and ms", ph.name);
                ph.hitches.push_back(makeHitch(h["t_s"].get<double>(), h["ms"].get<double>(), notes));
            }
        }
        if (p.contains("io_bursts")) {
            if (!p["io_bursts"].is_array()) return invalid("phase io_bursts must be an array", ph.name);
            for (const auto& b : p["io_bursts"]) {
                if (!b.is_object() || !b.contains("t_s") || !b.contains("mb") || !b["t_s"].is_number() || !b["mb"].is_number() || b.size() != 2)
                    return invalid("io burst needs exactly numeric t_s and mb", ph.name);
                ph.bursts.push_back(makeBurst(b["t_s"].get<double>(), b["mb"].get<double>(), notes));
            }
        }
        sc.phases.push_back(std::move(ph));
    }
    return sc;
}

// ---- Command line -------------------------------------------------------------------------------------------------

std::string usageText() {
    return
        "ludoris-test-renderer: self-owned D3D11 test renderer for Ludoris capture tests (test infrastructure, not shipped).\n"
        "Usage: ludoris-test-renderer [options]\n"
        "  --list-adapters | --print-adapter-only | --help\n"
        "  --adapter-luid <hex> | --adapter-index <n> | --adapter-vendor nvidia|amd|any\n"
        "  --width <px> --height <px> (default 1280x720)  --render-scale <0.25-2.0>\n"
        "  --borderless (cover the primary monitor without a title bar)\n"
        "  --present-interval 0|1  --cap-fps <f> (0 = uncapped)  --duration-s <s> (<=1800, default 10)  --seed <n>\n"
        "  --gpu-load <iterations>  --cpu-work-ms <ms>  --worker-threads <k> --worker-load-ms <ms of every 20>\n"
        "  --io-dir <dir> --io-burst \"<t_s>:<MB>,...\"  --hitch \"<t_s>:<ms>,...\"\n"
        "  --alloc churn:<MBps> | retain:<MB_per_min>:<cap_MB> | arena:<reserve_MB>:<commit_MB_per_s>\n"
        "  --thread-names  --wake-chain  --load-dll <t_s>  --runtime-shaders <n>@<t_s>\n"
        "  --scenario <json file or inline json> (schema ludoris.renderer_scenario/1.0)\n"
        "  --ground-truth <csv>\n"
        "Exit codes: 0 ok, 2 invalid usage, 3 runtime failure (no adapter, device, window or file error).\n";
}

Result<RendererOptions> parseCommandLine(const std::vector<std::string>& args) {
    RendererOptions o;
    std::map<std::string, std::string> kv;
    std::set<std::string> flags;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a.rfind("--", 0) != 0 || a.size() < 3) return invalid("unexpected argument", a);
        std::string key = a.substr(2);
        std::optional<std::string> inlineValue;
        if (const auto eq = key.find('='); eq != std::string::npos) {
            inlineValue = key.substr(eq + 1);
            key.resize(eq);
        }
        if (kFlags.count(key)) {
            if (inlineValue) return invalid("option takes no value", "--" + key);
            if (!flags.insert(key).second) return invalid("duplicate option", "--" + key);
            continue;
        }
        if (!kValued.count(key)) return invalid("unknown option", "--" + key);
        std::string value;
        if (inlineValue) {
            value = *inlineValue;
        } else {
            if (i + 1 >= args.size()) return invalid("option needs a value", "--" + key);
            value = args[++i];
            if (value.rfind("--", 0) == 0 && (kValued.count(value.substr(2)) || kFlags.count(value.substr(2))))
                return invalid("option needs a value", "--" + key);
        }
        if (!kv.emplace(key, value).second) return invalid("duplicate option", "--" + key);
    }

    const auto has = [&](const char* k) { return kv.count(k) != 0; };
    const auto val = [&](const char* k) -> const std::string& { return kv.at(k); };

    if (flags.count("help")) o.mode = Mode::Help;
    else if (flags.count("list-adapters")) o.mode = Mode::ListAdapters;
    else if (flags.count("print-adapter-only")) o.mode = Mode::PrintAdapterOnly;
    if (flags.count("list-adapters") && flags.count("print-adapter-only")) return invalid("--list-adapters and --print-adapter-only are exclusive");

    // Adapter
    if (has("adapter-luid") && has("adapter-index")) return invalid("--adapter-luid and --adapter-index are exclusive");
    if (has("adapter-luid")) {
        LUDORIS_TRY(v, parseHex64(val("adapter-luid"), "--adapter-luid"));
        o.adapter.luid = v.value();
    }
    if (has("adapter-index")) {
        LUDORIS_TRY(v, parseInt(val("adapter-index"), "--adapter-index"));
        if (v.value() < 0 || v.value() > 63) return invalid("--adapter-index out of range 0..63", val("adapter-index"));
        o.adapter.index = static_cast<int>(v.value());
    }
    if (has("adapter-vendor")) {
        const std::string& s = val("adapter-vendor");
        if (s == "nvidia") o.adapter.vendor = VendorFilter::Nvidia;
        else if (s == "amd") o.adapter.vendor = VendorFilter::Amd;
        else if (s == "any") o.adapter.vendor = VendorFilter::Any;
        else return invalid("--adapter-vendor must be nvidia, amd or any", s);
    }

    // Output
    o.borderless = flags.count("borderless") != 0;
    if (has("width")) {
        LUDORIS_TRY(v, parseInt(val("width"), "--width"));
        o.width = static_cast<int>(clampNotedInt(v.value(), limits::kMinWindow, limits::kMaxWidth, "width", o.notes));
    }
    if (has("height")) {
        LUDORIS_TRY(v, parseInt(val("height"), "--height"));
        o.height = static_cast<int>(clampNotedInt(v.value(), limits::kMinWindow, limits::kMaxHeight, "height", o.notes));
    }
    if (has("seed")) {
        LUDORIS_TRY(v, parseUnsigned(val("seed"), "--seed"));
        o.seed = v.value();
    }

    // Base workload (from the command line)
    WorkloadParams base;
    if (has("render-scale")) {
        LUDORIS_TRY(v, parseDouble(val("render-scale"), "--render-scale"));
        base.renderScale = Clamped::renderScale(v.value(), o.notes);
    }
    if (has("present-interval")) {
        LUDORIS_TRY(v, parseInt(val("present-interval"), "--present-interval"));
        base.presentInterval = Clamped::presentInterval(v.value(), o.notes);
    }
    if (has("cap-fps")) {
        LUDORIS_TRY(v, parseDouble(val("cap-fps"), "--cap-fps"));
        base.capFps = Clamped::capFps(v.value(), o.notes);
    }
    if (has("gpu-load")) {
        LUDORIS_TRY(v, parseInt(val("gpu-load"), "--gpu-load"));
        base.gpuLoad = Clamped::gpuLoad(v.value(), o.notes);
    }
    if (has("cpu-work-ms")) {
        LUDORIS_TRY(v, parseDouble(val("cpu-work-ms"), "--cpu-work-ms"));
        base.cpuWorkMs = Clamped::cpuWorkMs(v.value(), o.notes);
    }
    if (has("worker-threads")) {
        LUDORIS_TRY(v, parseInt(val("worker-threads"), "--worker-threads"));
        base.workerThreads = Clamped::workerThreads(v.value(), o.notes);
    }
    if (has("worker-load-ms")) {
        LUDORIS_TRY(v, parseDouble(val("worker-load-ms"), "--worker-load-ms"));
        base.workerLoadMs = Clamped::workerLoadMs(v.value(), o.notes);
    }
    if (has("alloc")) {
        LUDORIS_TRY(v, parseAllocSpec(val("alloc"), o.notes));
        base.alloc = v.value();
    }

    // Timeline
    bool durationGiven = false;
    double durationS = limits::kDefaultDurationS;
    if (has("duration-s")) {
        LUDORIS_TRY(v, parseDouble(val("duration-s"), "--duration-s"));
        durationS = clampNoted(v.value(), limits::kMinDurationS, limits::kMaxDurationS, "duration-s", o.notes);
        durationGiven = true;
    }
    RunPlan& plan = o.plan;
    if (has("hitch")) {
        LUDORIS_TRY(v, parseHitchList(val("hitch"), o.notes));
        plan.hitches = v.value();
    }
    if (has("io-burst")) {
        LUDORIS_TRY(v, parseBurstList(val("io-burst"), o.notes));
        plan.bursts = v.value();
    }

    if (has("scenario")) {
        LUDORIS_TRY(text, readScenarioText(val("scenario")));
        LUDORIS_TRY(sc, parseScenarioJson(text.value(), o.notes));
        double t = 0;
        for (const auto& ps : sc.value().phases) {
            Phase ph;
            ph.name = ps.name;
            ph.startS = t;
            t += ps.durationS;
            ph.endS = t;
            ph.params = base;
            if (ps.gpuLoad) ph.params.gpuLoad = *ps.gpuLoad;
            if (ps.cpuWorkMs) ph.params.cpuWorkMs = *ps.cpuWorkMs;
            if (ps.workerThreads) ph.params.workerThreads = *ps.workerThreads;
            if (ps.workerLoadMs) ph.params.workerLoadMs = *ps.workerLoadMs;
            if (ps.capFps) ph.params.capFps = *ps.capFps;
            if (ps.presentInterval) ph.params.presentInterval = *ps.presentInterval;
            if (ps.renderScale) ph.params.renderScale = *ps.renderScale;
            if (ps.alloc) ph.params.alloc = *ps.alloc;
            for (auto h : ps.hitches) {
                h.tS += ph.startS;
                plan.hitches.push_back(h);
            }
            for (auto b : ps.bursts) {
                b.tS += ph.startS;
                plan.bursts.push_back(b);
            }
            plan.phases.push_back(std::move(ph));
        }
        double total = std::min(t, limits::kMaxDurationS);
        if (durationGiven) total = std::min(total, durationS);
        plan.durationS = total;
        std::stable_sort(plan.hitches.begin(), plan.hitches.end(), [](const Hitch& a, const Hitch& b) { return a.tS < b.tS; });
        std::stable_sort(plan.bursts.begin(), plan.bursts.end(), [](const IoBurst& a, const IoBurst& b) { return a.tS < b.tS; });
        if (plan.hitches.size() > limits::kMaxHitches) plan.hitches.resize(limits::kMaxHitches);
        if (plan.bursts.size() > limits::kMaxBursts) plan.bursts.resize(limits::kMaxBursts);
    } else {
        plan.durationS = durationS;
        plan.phases.push_back(Phase{"main", 0.0, durationS, base});
    }

    o.threadNames = flags.count("thread-names") != 0;
    o.wakeChain = flags.count("wake-chain") != 0;
    if (has("load-dll")) {
        LUDORIS_TRY(v, parseDouble(val("load-dll"), "--load-dll"));
        o.loadDllAtS = clampNoted(v.value(), 0.0, limits::kMaxEventTimeS, "load-dll time", o.notes);
    }
    if (has("runtime-shaders")) {
        LUDORIS_TRY(v, parseRuntimeShaders(val("runtime-shaders"), o.notes));
        o.runtimeShaders = v.value();
    }

    if (has("io-dir")) o.ioDir = pathFromUtf8(val("io-dir"));
    if (!plan.bursts.empty() && o.ioDir.empty()) return invalid("io bursts need --io-dir <directory>");
    if (has("ground-truth")) {
        o.groundTruth = pathFromUtf8(val("ground-truth"));
        if (o.groundTruth.empty()) return invalid("--ground-truth needs a path");
    }
    return o;
}

}  // namespace ludoris::renderer
