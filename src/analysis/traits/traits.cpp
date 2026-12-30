#include "traits.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

namespace ludoris::analysis::traits {

namespace {

constexpr double kMiB = 1048576.0;
constexpr double kGiB = 1024.0 * kMiB;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

std::optional<double> numberOf(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<bool> boolOf(const std::string& text) {
    const std::string v = lower(text);
    if (v == "true" || v == "on" || v == "yes" || v == "allow" || contains(v, "on (") || v == "fast") return true;
    if (v == "false" || v == "off" || v == "no" || v == "disallow") return false;
    if (const auto n = numberOf(v)) return *n > 0;
    return std::nullopt;
}

void addOnce(std::vector<std::string>& list, const std::string& value) {
    if (!value.empty() && std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
}

// ---- what the newest recording that has something says ----

template <class Has>
const Recording* latestWith(const Inputs& in, Has has) {
    for (auto it = in.recordings.rbegin(); it != in.recordings.rend(); ++it)
        if (has(*it)) return &*it;
    return nullptr;
}

const nlohmann::json* factOf(const Recording& r, const char* kind) {
    for (const auto& f : r.observed.facts)
        if (f.kind == kind) return &f.value;
    return nullptr;
}

const Recording* latestWithFact(const Inputs& in, const char* kind) {
    return latestWith(in, [kind](const Recording& r) { return factOf(r, kind) != nullptr; });
}

bool anyDetailed(const Inputs& in) {
    return std::any_of(in.recordings.begin(), in.recordings.end(), [](const Recording& r) { return r.detailed; });
}

struct LoadedModule {
    std::string name, role;
};
// Libraries seen in the newest recording that recorded them.
struct Modules {
    const Recording* recording = nullptr;
    std::vector<LoadedModule> list;
};
Modules loadedModules(const Inputs& in) {
    Modules out;
    out.recording = latestWithFact(in, "modules_summary");
    if (!out.recording) return out;
    for (const auto& f : out.recording->observed.facts)
        if (f.kind == "module") out.list.push_back({lower(f.value.value("name", std::string())), f.value.value("role", std::string())});
    return out;
}

// The newest value of a setting from one source; recordings first, then what the profile reads now.
const SettingValue* setting(const Inputs& in, const char* meaning, const char* source) {
    const auto find = [&](const std::vector<SettingValue>& list) -> const SettingValue* {
        for (const auto& s : list)
            if (s.meaning == meaning && s.source == source) return &s;
        return nullptr;
    };
    if (const auto* r = latestWith(in, [](const Recording& x) { return !x.settings.empty(); }))
        if (const auto* s = find(r->settings)) return s;
    return find(in.settingsNow);
}

const ExperimentResult* experimentOf(const Inputs& in, const char* id) {
    for (auto it = in.experiments.rbegin(); it != in.experiments.rend(); ++it)
        if (it->id == id && it->clear) return &*it;
    return nullptr;
}

// ---- how sure ----

Trait make(const char* id, Group group) {
    Trait t;
    t.id = id;
    t.group = group;
    return t;
}

Trait unknown(Trait t, Why why) {
    t.level = Level::Unknown;
    t.why = why;
    t.value.clear();
    return t;
}

// Possible from one kind of source, Likely when two agree, and only Possible when anything speaks against it.
Level judged(const Trait& t) {
    std::set<char> letters;
    for (const auto& s : t.sources) letters.insert(s.letter);
    if (!t.against.empty()) return Level::Possible;
    return letters.size() >= 2 ? Level::Likely : Level::Possible;
}

// A guided experiment raises what it supports to Likely and lowers what it speaks against.
void confirm(const Inputs& in, Trait& t, const char* experiment) {
    if (const auto* x = experimentOf(in, experiment)) {
        if (x->supports) {
            t.sources.push_back({'X', experiment, {}, {}});
            if (t.level != Level::Unknown && t.level < Level::Likely) t.level = Level::Likely;
        } else {
            t.against.push_back({'X', experiment, {}, {}});
            if (t.level > Level::Possible) t.level = Level::Possible;
        }
        return;
    }
    if (t.level < Level::Likely) t.experiment = experiment;
}

std::string rounded(double v, int decimals = 0) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, v);
    return buffer;
}

// ---- graphics ----

Trait graphicsApi(const Inputs& in) {
    auto t = make("graphics_api", Group::Graphics);
    const auto modules = loadedModules(in);
    static constexpr std::pair<const char*, const char*> kLoaded[] = {
        {"d3d12core.dll", "Direct3D 12"}, {"d3d12.dll", "Direct3D 12"}, {"vulkan-1.dll", "Vulkan"},
        {"d3d11.dll", "Direct3D 11"},     {"d3d9.dll", "Direct3D 9"},   {"opengl32.dll", "OpenGL"}};
    for (const auto& [dll, name] : kLoaded)
        for (const auto& m : modules.list)
            if (m.name == dll) {
                addOnce(t.names, name);
                t.sources.push_back({'K', dll, modules.recording->sessionId, {}});
            }
    if (!t.names.empty()) {
        t.value = t.names.front();
        t.level = Level::Observed;
        return t;
    }
    // Several rules can point at one library (an import and a function name), so the library is named once.
    static constexpr std::pair<const char*, const char*> kInFiles[] = {
        {"d3d12", "Direct3D 12"}, {"vulkan", "Vulkan"},    {"d3d11", "Direct3D 11"},
        {"d3d10", "Direct3D 10"}, {"d3d9", "Direct3D 9"}, {"opengl", "OpenGL"}};
    for (const auto& [preferred, name] : kInFiles)
        for (const auto& f : in.files) {
            if (f.area != "graphics_api" || !contains(lower(f.ruleId), preferred)) continue;
            addOnce(t.names, name);
            t.sources.push_back({'F', f.module.empty() ? f.source : f.module, {}, f.ruleId});
        }
    // How the frames were handed to Windows narrows it down: a weak second source, or a disagreement to show.
    if (const auto* r = latestWithFact(in, "present_runtime")) {
        const std::string runtime = factOf(*r, "present_runtime")->value("runtime", std::string());
        const auto fits = [&](const std::string& name) {
            const bool d3d9 = contains(name, "Direct3D 9"), other = contains(name, "Vulkan") || contains(name, "OpenGL");
            if (runtime == "D3D9") return d3d9;
            if (runtime == "DXGI") return !d3d9 && !other;
            return other;
        };
        if (runtime == "DXGI" || runtime == "D3D9" || runtime == "Other") {
            const Source source{'P', "frames presented through " + runtime, r->sessionId, {}};
            const auto match = std::find_if(t.names.begin(), t.names.end(), fits);
            if (match != t.names.end()) {
                std::rotate(t.names.begin(), match, match + 1);
                t.sources.push_back(source);
            } else if (!t.names.empty()) {
                t.against.push_back(source);
            } else {
                t.names.push_back(runtime == "DXGI" ? "Direct3D 10, 11 or 12" : runtime == "D3D9" ? "Direct3D 9" : "Vulkan or OpenGL");
                t.sources.push_back(source);
            }
        }
    }
    if (t.names.empty())
        return unknown(std::move(t), !in.inspected ? Why::NotInspected : in.encryptedCode ? Why::EncryptedCode : Why::NotReported);
    t.value = t.names.front();
    t.level = judged(t);
    return t;
}

std::string presentedAs(PresentModeKind mode) {
    switch (mode) {
        case PresentModeKind::HardwareLegacyFlip:
        case PresentModeKind::HardwareLegacyCopy: return "exclusive";
        case PresentModeKind::HardwareIndependentFlip: return "direct";
        case PresentModeKind::HardwareComposedIndependentFlip: return "overlay_plane";
        case PresentModeKind::ComposedFlip:
        case PresentModeKind::ComposedCopyGpuGdi:
        case PresentModeKind::ComposedCopyCpuGdi:
        case PresentModeKind::ComposedAtlas: return "composed";
        default: return {};
    }
}

// The window mode a game's own setting asks for; empty when the value is not one Ludoris knows.
std::string askedWindowMode(const SettingValue& s) {
    const std::string key = lower(s.key);
    const std::string v = lower(s.value);
    if (contains(key, "fullscreenmode") || contains(key, "fullscreen mode")) {
        if (v == "0") return "exclusive";
        if (v == "1") return "borderless";
        if (v == "2" || v == "3") return "windowed";
    }
    if (contains(v, "borderless")) return "borderless";
    if (v == "windowed" || v == "window") return "windowed";
    if (v == "fullscreen" || v == "exclusive") return "exclusive";
    return {};
}

Trait windowMode(const Inputs& in) {
    auto t = make("window_mode", Group::Graphics);
    const auto* r = latestWith(in, [](const Recording& x) {
        return x.observed.presentation && !presentedAs(x.observed.presentation->mode).empty();
    });
    std::string measured, asked;
    if (r) {
        measured = presentedAs(r->observed.presentation->mode);
        t.numbers["share"] = r->observed.presentation->share;
        t.sources.push_back({'P', std::string(toString(r->observed.presentation->mode)), r->sessionId, {}});
    }
    if (const auto* s = setting(in, "window_mode", "game settings")) {
        asked = askedWindowMode(*s);
        if (!asked.empty()) {
            const bool clash = (asked == "windowed" && measured == "exclusive") || (asked == "exclusive" && measured == "composed");
            (clash ? t.against : t.sources).push_back({'G', s->key + " = " + s->value, {}, {}});
        }
    }
    if (measured.empty() && asked.empty()) return unknown(std::move(t), r ? Why::NotReported : Why::NotRecorded);
    t.value = measured.empty() ? asked : measured;
    if (!asked.empty()) t.names.push_back(asked);
    t.level = judged(t);
    confirm(in, t, "display_cap");
    return t;
}

Trait vsync(const Inputs& in) {
    auto t = make("vsync", Group::Graphics);
    const auto* r = latestWith(in, [](const Recording& x) { return x.observed.presentation && vsyncOf(*x.observed.presentation); });
    std::optional<bool> measured, asked;
    if (r) {
        measured = vsyncOf(*r->observed.presentation);
        t.sources.push_back({'P', "sync interval " + std::to_string(*r->observed.presentation->syncInterval), r->sessionId, {}});
    }
    // A driver override wins over the game's own switch.
    const auto* s = setting(in, "vsync", "NVIDIA profile");
    if (!s || !boolOf(s->value)) s = setting(in, "vsync", "game settings");
    if (s) {
        asked = boolOf(s->value);
        if (asked) (measured && *measured != *asked ? t.against : t.sources).push_back({'G', s->key + " = " + s->value, {}, {}});
    }
    if (!measured && !asked) return unknown(std::move(t), r ? Why::NotReported : Why::NotRecorded);
    t.value = measured.value_or(asked.value_or(false)) ? "on" : "off";
    t.level = judged(t);
    confirm(in, t, "display_cap");
    return t;
}

Trait variableRefresh(const Inputs& in) {
    auto t = make("variable_refresh", Group::Graphics);
    const SettingValue* gsync = setting(in, "gsync", "NVIDIA profile");
    const bool off = gsync && boolOf(gsync->value) == std::optional<bool>(false);
    if (off) {
        t.value = "off";
        t.sources.push_back({'G', gsync->key + " = " + gsync->value, {}, {}});
        t.level = judged(t);
        return t;
    }
    // Tearing allowed while frames reach the screen below its refresh rate at no fixed cadence looks like variable refresh.
    const auto* r = latestWith(in, [](const Recording& x) {
        return x.observed.presentation && x.observed.presentation->allowsTearing && x.shownFps && !x.observed.displays.empty();
    });
    if (!r) return unknown(std::move(t), in.recordings.empty() ? Why::NotRecorded : Why::NotReported);
    const double refresh = r->observed.displays.back().refreshHz;
    const bool evenlyPaced = std::any_of(r->findings.begin(), r->findings.end(),
                                         [](const FindingFact& f) { return f.ruleId == "D11"; });
    if (!*r->observed.presentation->allowsTearing || evenlyPaced || *r->shownFps >= refresh - 2)
        return unknown(std::move(t), Why::NotReported);
    t.value = "seems_on";
    t.numbers["shown_fps"] = *r->shownFps;
    t.numbers["refresh_hz"] = refresh;
    t.sources.push_back({'P', "tearing allowed, uneven cadence below the refresh rate", r->sessionId, {}});
    if (gsync) t.sources.push_back({'G', gsync->key + " = " + gsync->value, {}, {}});
    t.level = judged(t);
    return t;
}

Trait frameCap(const Inputs& in) {
    auto t = make("frame_cap", Group::Graphics);
    std::optional<double> game, driver;
    if (const auto* s = setting(in, "frame_cap", "game settings")) game = numberOf(s->value);
    if (const auto* s = setting(in, "frame_cap", "NVIDIA profile")) driver = numberOf(s->value);
    std::optional<double> limit;
    if (game && *game > 0) limit = *game;
    if (driver && *driver > 0 && (!limit || *driver < *limit)) limit = *driver;

    const auto* r = latestWith(in, [](const Recording& x) { return x.drawnFps.has_value(); });
    std::optional<double> measured;
    bool atScreen = false;
    if (r)
        for (const auto& f : r->findings) {
            if (f.ruleId != "D11") continue;
            atScreen = f.classification == "display_limit";
            if (const auto it = f.evidence.find("matching_frame_rate"); it != f.evidence.end()) measured = it->second;
            else if (r->drawnFps) measured = *r->drawnFps;
        }
    if (measured) {
        t.numbers["measured_fps"] = *measured;
        t.sources.push_back({'P', "frames paced at " + rounded(*measured) + " per second", r->sessionId, {}});
    }
    if (game) {
        if (*game > 0) t.numbers["game_fps"] = *game;
        Source s{'G', "game settings cap " + (*game > 0 ? rounded(*game) : std::string("none")), {}, {}};
        const bool driverCaps = driver && *driver > 0;
        const bool clash = (measured && !atScreen && (*game <= 0 || std::fabs(*game - *measured) > 0.05 * *measured) && !driverCaps) ||
                           (r && *game > 0 && *r->drawnFps > 1.1 * *game);
        (clash ? t.against : t.sources).push_back(std::move(s));
    }
    if (driver && *driver > 0) {
        t.numbers["driver_fps"] = *driver;
        t.sources.push_back({'G', "driver cap " + rounded(*driver), {}, {}});
    }
    // "No cap" in the driver is evidence only when no cap was measured either.
    if (!measured && driver && *driver <= 0) t.sources.push_back({'G', "driver cap none", {}, {}});
    if (measured && atScreen) t.value = "display";
    else if (measured) t.value = "capped";
    else if (limit) t.value = "set";
    else if (game || driver) t.value = "none";
    else return unknown(std::move(t), r ? Why::NoSettings : Why::NotRecorded);
    t.level = judged(t);
    confirm(in, t, "display_cap");
    return t;
}

// Upscaling and frame generation: what the files carry, and what a detailed recording saw loaded.
Trait technology(const Inputs& in, const char* id, const char* area, const char* role) {
    auto t = make(id, Group::Graphics);
    const auto modules = loadedModules(in);
    for (const auto& m : modules.list)
        if (m.role == role) {
            addOnce(t.names, m.name);
            t.sources.push_back({'K', m.name, modules.recording->sessionId, {}});
        }
    if (!t.names.empty()) {
        t.value = "loaded";
        t.level = Level::Observed;
        return t;
    }
    for (const auto& f : in.files)
        if (f.area == area) {
            addOnce(t.names, f.label);
            t.sources.push_back({'F', f.module.empty() ? f.source : f.module, {}, f.ruleId});
        }
    if (!in.inspected) return unknown(std::move(t), Why::NotInspected);
    if (t.names.empty()) {
        if (in.encryptedCode) return unknown(std::move(t), Why::EncryptedCode);
        t.value = "none_found";
        t.sources.push_back({'F', "no matching library or name", {}, {}});
        t.level = Level::Possible;
        return t;
    }
    t.value = "available";
    t.level = Level::Observed;
    return t;
}

Trait gpuWork(const Inputs& in) {
    auto t = make("gpu_work", Group::Graphics);
    const auto* r = latestWith(in, [](const Recording& x) { return x.gpu3dPercent || x.gpuComputePercent; });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    if (r->gpu3dPercent) t.numbers["3d_percent"] = *r->gpu3dPercent;
    if (r->gpuComputePercent) t.numbers["compute_percent"] = *r->gpuComputePercent;
    if (r->gpuCopyPercent) t.numbers["copy_percent"] = *r->gpuCopyPercent;
    t.value = r->gpuComputePercent.value_or(0) >= 10 ? "graphics_and_compute" : "graphics";
    t.sources.push_back({'S', "per-process graphics engines", r->sessionId, {}});
    t.level = Level::Observed;
    confirm(in, t, "gpu_limit");
    return t;
}

// ---- processor ----

Why threadsMissing(const Inputs& in) {
    const auto* r = latestWith(in, [](const Recording& x) { return !x.observed.threadSamplingNote.empty(); });
    return r ? Why::ThreadsSkipped : Why::NotRecorded;
}

Trait busyThread(const Inputs& in) {
    auto t = make("busy_thread", Group::Processor);
    const auto* r = latestWith(in, [](const Recording& x) { return x.busiestThreadCores.has_value(); });
    if (!r) return unknown(std::move(t), threadsMissing(in));
    t.numbers["cores"] = *r->busiestThreadCores;
    t.value = *r->busiestThreadCores >= 0.85 ? "yes" : "no";
    t.sources.push_back({r->detailed ? 'K' : 'T', "busiest thread " + rounded(*r->busiestThreadCores, 2) + " cores", r->sessionId, {}});
    t.level = r->detailed ? Level::Observed : Level::Likely;
    confirm(in, t, "cpu_limit");
    return t;
}

const Recording* latestWithThreads(const Inputs& in) {
    return latestWith(in, [](const Recording& x) { return !x.observed.threads.empty() && x.seconds > 0; });
}

Trait workerThreads(const Inputs& in) {
    auto t = make("worker_threads", Group::Processor);
    const auto* r = latestWithThreads(in);
    if (!r) return unknown(std::move(t), threadsMissing(in));
    int active = 0;
    for (const auto& th : r->observed.threads)
        if (th.cpuSeconds && *th.cpuSeconds >= 0.05 * r->seconds) ++active;
    t.numbers["active"] = active;
    t.numbers["seen"] = static_cast<double>(r->observed.threads.size());
    if (r->observed.peakThreadCount) t.numbers["peak"] = *r->observed.peakThreadCount;
    t.value = std::to_string(active);
    t.sources.push_back({r->detailed ? 'K' : 'T', std::to_string(active) + (active == 1 ? " thread" : " threads") + " using processor time", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

// What a known engine calls its threads (engine_threads/1.0.0). Names are matched at their start, without case, from
// Unreal's public source and forum posts and from the thread names Unity gives in its players.
std::string engineRole(const std::string& engine, const ThreadObservation& th) {
    static constexpr std::pair<const char*, const char*> kUnreal[] = {
        {"gamethread", "game"},          {"renderthread", "render"},        {"rhithread", "rhi"},
        {"rhisubmissionthread", "rhi"},  {"rhiinterruptthread", "rhi"},     {"foreground worker", "workers"},
        {"background worker", "workers"}, {"reserve worker", "workers"},    {"taskgraphthread", "workers"},
        {"poolthread", "workers"},       {"backgroundthreadpool", "workers"}, {"audiomixerrenderthread", "audio"},
        {"audiothread", "audio"},        {"iodispatcher", "loading"},       {"ioservice", "loading"},
        {"iothreadpool", "loading"},     {"fasyncloadingthread", "loading"}, {"fasyncpurge", "loading"},
        {"psoprecompilepool", "shaders"}};
    static constexpr std::pair<const char*, const char*> kUnity[] = {
        {"unitygfxdeviceworker", "render"}, {"job.worker", "workers"},          {"background job.worker", "workers"},
        {"loading.preloadmanager", "loading"}, {"loading.asyncread", "loading"}, {"loading.prefetch", "loading"},
        {"background prefetchjobs.worker", "loading"}, {"gc finalizer", "cleanup"}, {"finalizer", "cleanup"},
        {"gc marker", "cleanup"},         {"batchdeleteobjects", "cleanup"},    {"assetgarbagecollectorhelper", "cleanup"}};
    const std::string name = lower(th.name);
    const auto match = [&](const auto& table) -> std::string {
        for (const auto& [prefix, role] : table)
            if (name.rfind(prefix, 0) == 0) return role;
        return {};
    };
    std::string role = engine == "unreal" ? match(kUnreal) : engine == "unity" ? match(kUnity) : std::string();
    // The first thread the program made runs the game's main loop, which both engines call the game or main thread.
    if (role.empty() && th.number == 1 && (engine == "unreal" || engine == "unity")) role = "game";
    return role;
}

Trait engineBusiest(const Inputs& in) {
    auto t = make("engine_busiest", Group::Processor);
    if (in.engine.empty()) return unknown(std::move(t), in.inspected ? Why::NotReported : Why::NotInspected);
    const auto* r = latestWith(in, [](const Recording& x) { return !x.busiestInSlowSeconds.empty() && !x.observed.threads.empty(); });
    if (!r) return unknown(std::move(t), threadsMissing(in));
    std::map<std::string, int> counts;
    for (const int number : r->busiestInSlowSeconds) {
        const auto found = std::find_if(r->observed.threads.begin(), r->observed.threads.end(),
                                        [&](const ThreadObservation& th) { return th.number == number; });
        const std::string role = found == r->observed.threads.end() ? std::string() : engineRole(in.engine, *found);
        ++counts[role.empty() ? "other" : role];
    }
    const auto most = std::max_element(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    const auto total = static_cast<double>(r->busiestInSlowSeconds.size());
    if (most->first == "other") return unknown(std::move(t), Why::NotReported);
    t.value = most->first;
    t.numbers["share"] = static_cast<double>(most->second) / total;
    t.numbers["seconds"] = total;
    t.sources.push_back({'T', "busiest thread in each second with the slowest frames", r->sessionId, {}});
    // A limit on the processor side found in the same recording supports it; the names alone do not prove it.
    const bool supported = std::any_of(r->findings.begin(), r->findings.end(),
                                       [](const FindingFact& f) { return f.ruleId == "D02" || f.ruleId == "D03"; });
    t.level = supported ? Level::Likely : Level::Possible;
    return t;
}

Trait threadRoles(const Inputs& in) {
    auto t = make("thread_roles", Group::Processor);
    const auto* r = latestWithThreads(in);
    if (!r) return unknown(std::move(t), threadsMissing(in));
    if (!in.engine.empty()) {
        std::map<std::string, int> counts;
        for (const auto& th : r->observed.threads)
            if (const std::string role = engineRole(in.engine, th); !role.empty()) ++counts[role];
        if (!counts.empty()) {
            for (const auto& [role, count] : counts) {
                t.names.push_back(role);
                t.numbers[role] = count;
            }
            t.value = "engine";
            t.sources.push_back({'T', in.engine == "unreal" ? "Unreal\xE2\x80\x99s thread names" : "Unity\xE2\x80\x99s thread names", r->sessionId, {}});
            t.level = Level::Possible;
            return t;
        }
    }
    static constexpr std::pair<const char*, const char*> kRoles[] = {
        {"rhi", "rendering"},    {"render", "rendering"}, {"audio", "audio"},      {"xaudio", "audio"}, {"gamethread", "main"},
        {"main", "main"},        {"loading", "loading"},  {"stream", "loading"},   {"asyncload", "loading"},
        {"worker", "workers"},   {"job", "workers"},      {"taskgraph", "workers"}, {"pool", "workers"}};
    std::map<std::string, int> counts;
    for (const auto& th : r->observed.threads) {
        if (th.name.empty()) continue;
        const std::string name = lower(th.name);
        for (const auto& [part, role] : kRoles)
            if (contains(name, part)) {
                ++counts[role];
                break;
            }
    }
    if (counts.empty()) return unknown(std::move(t), Why::NotReported);
    for (const auto& [role, count] : counts) {
        t.names.push_back(role);
        t.numbers[role] = count;
    }
    t.value = "named";
    t.sources.push_back({'T', "thread names", r->sessionId, {}});
    t.level = Level::Possible;
    return t;
}

// A value only the detailed recording produces.
std::optional<Trait> missingDetail(const Inputs& in, Trait& t, const Recording* r) {
    if (r) return std::nullopt;
    return unknown(std::move(t), anyDetailed(in) ? Why::NotReported : Why::NeedsAdministrator);
}

Trait wakePairs(const Inputs& in) {
    auto t = make("wake_pairs", Group::Processor);
    const auto* r = latestWith(in, [](const Recording& x) { return !x.observed.wakePairs.empty(); });
    if (auto m = missingDetail(in, t, r)) return *m;
    for (const auto& p : r->observed.wakePairs)
        if (t.names.size() < 3) t.names.push_back(p.from + " -> " + p.to);
    t.value = "seen";
    t.sources.push_back({'K', "wake-ups between threads", r->sessionId, {}});
    t.level = Level::Possible;
    return t;
}

// Whether the busiest thread stayed within one group of cores (on some processors, the cores that share a cache).
Trait coreMovement(const Inputs& in) {
    auto t = make("core_movement", Group::Processor);
    const auto* r = latestWith(in, [](const Recording& x) {
        return x.seconds > 0 && x.observed.coreGroups.has_value() && !x.observed.tracedThreads.empty();
    });
    if (auto m = missingDetail(in, t, r)) return *m;
    t.numbers["groups"] = *r->observed.coreGroups;
    if (*r->observed.coreGroups < 2) {
        t.value = "one_group";
    } else {
        // The trace lists its threads busiest first.
        const double perSecond = static_cast<double>(r->observed.tracedThreads.front().groupMoves) / r->seconds;
        t.numbers["per_second"] = perSecond;
        t.value = perSecond >= 1 ? "moves" : "stays";
    }
    t.sources.push_back({'K', "moves between core groups", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

// The entries of one list in the processor samples, biggest first.
Trait sampleShares(const Inputs& in, const char* id, const char* list, const char* label) {
    auto t = make(id, Group::Processor);
    const auto* r = latestWithFact(in, "cpu_samples");
    if (auto m = missingDetail(in, t, r)) return *m;
    std::vector<std::pair<double, std::string>> shares;
    for (const auto& e : factOf(*r, "cpu_samples")->value(list, nlohmann::json::array()))
        shares.emplace_back(e.value("share", 0.0), e.value(label, std::string()));
    std::sort(shares.rbegin(), shares.rend());
    for (const auto& [share, name] : shares) {
        if (t.names.size() == 4 || name.empty()) continue;
        t.names.push_back(name);
        t.numbers[name] = share;
    }
    if (t.names.empty()) return unknown(std::move(t), Why::NotReported);
    t.value = t.names.front();
    t.sources.push_back({'K', "processor samples", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

// ---- memory ----

// The busiest functions of the game's own code. Names exist only where deeper analysis of the same file found them.
Trait hotCode(const Inputs& in) {
    auto t = make("hot_code", Group::Processor);
    const auto* r = latestWith(in, [](const Recording& x) { return x.observed.cpuSamples && !x.observed.cpuSamples->functions.empty(); });
    if (auto m = missingDetail(in, t, r)) return *m;
    bool named = false;
    for (const auto& f : r->observed.cpuSamples->functions) {
        if (t.names.size() == 5) break;
        const auto known = r->functionNames.find(f.rva);
        std::string name;
        if (known != r->functionNames.end()) {
            name = known->second;
            named = true;
        } else {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "function at 0x%X", static_cast<unsigned>(f.rva));
            name = buffer;
        }
        if (t.numbers.count(name)) continue;
        t.names.push_back(name);
        t.numbers[name] = f.share;
    }
    t.value = named ? "named" : "unnamed";
    t.sources.push_back({'K', "processor samples in the game\xE2\x80\x99s code", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

Trait reserveUpFront(const Inputs& in) {
    auto t = make("memory_reserve", Group::Memory);
    const auto* r = latestWith(in, [](const Recording& x) { return x.virtualPeak && x.privatePeak; });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    // Above a terabyte the figure is Windows' own protection tables, which say nothing about the game.
    if (*r->virtualPeak >= 1024 * kGiB) return unknown(std::move(t), Why::NotReported);
    t.numbers["reserved_bytes"] = *r->virtualPeak;
    t.numbers["used_bytes"] = *r->privatePeak;
    t.value = *r->virtualPeak > 3 * *r->privatePeak && *r->virtualPeak - *r->privatePeak > 2 * kGiB ? "yes" : "no";
    t.sources.push_back({'S', "address space and private memory", r->sessionId, {}});
    if (const auto* k = latestWithFact(in, "alloc")) {
        const auto* a = factOf(*k, "alloc");
        const bool reservesAhead = a->value("reserve_per_s", 0.0) < a->value("commit_per_s", 0.0);
        if ((t.value == "yes") == reservesAhead) t.sources.push_back({'K', "reserve and commit requests", k->sessionId, {}});
    }
    t.level = judged(t);
    return t;
}

Trait growthPattern(const Inputs& in) {
    auto t = make("memory_growth", Group::Memory);
    const auto* r = latestWith(in, [](const Recording& x) {
        return x.seconds >= 60 && x.privateStart && x.privateEarly && x.privateEnd && x.privatePeak;
    });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    const double growth = *r->privatePeak - *r->privateStart;
    t.numbers["start_bytes"] = *r->privateStart;
    t.numbers["peak_bytes"] = *r->privatePeak;
    if (growth < std::max(100 * kMiB, 0.05 * *r->privatePeak)) t.value = "level";
    else if (*r->privateEarly - *r->privateStart >= 0.7 * growth) t.value = "while_loading";
    else if (*r->privateEnd - *r->privateEarly >= 0.5 * growth) t.value = "steady";
    else t.value = "steps";
    t.sources.push_back({'S', "private memory over time", r->sessionId, {}});
    t.level = Level::Likely;
    confirm(in, t, "memory_growth");
    return t;
}

Trait reuse(const Inputs& in) {
    auto t = make("memory_reuse", Group::Memory);
    std::vector<const Recording*> runs;
    const auto* last = latestWith(in, [](const Recording& x) { return x.privatePeak && x.seconds >= 60; });
    if (last)
        for (const auto& r : in.recordings)
            if (r.privatePeak && r.seconds >= 60 && r.route == last->route) runs.push_back(&r);
    const auto* x = experimentOf(in, "memory_growth");
    if (runs.size() < 2 && !x) {
        auto out = unknown(std::move(t), Why::NotRecorded);
        out.experiment = "memory_growth";
        return out;
    }
    if (runs.size() >= 2) {
        const double first = *runs.front()->privatePeak, newest = *runs.back()->privatePeak;
        t.numbers["first_peak_bytes"] = first;
        t.numbers["last_peak_bytes"] = newest;
        t.numbers["runs"] = static_cast<double>(runs.size());
        t.value = newest > 1.1 * first ? "keeps_adding" : "reuses";
        t.sources.push_back({'S', std::to_string(runs.size()) + " recordings of the same route", runs.back()->sessionId, {}});
    } else {
        t.value = x->supports ? "keeps_adding" : "reuses";
    }
    t.level = Level::Possible;
    if (x) {
        const bool agrees = (t.value == "keeps_adding") == x->supports;
        (agrees ? t.sources : t.against).push_back({'X', "memory_growth", {}, {}});
        t.level = agrees ? Level::Likely : Level::Possible;
    } else {
        t.experiment = "memory_growth";
    }
    return t;
}

Trait allocationChurn(const Inputs& in) {
    auto t = make("allocation_churn", Group::Memory);
    const auto* r = latestWithFact(in, "alloc");
    if (auto m = missingDetail(in, t, r)) return *m;
    const auto* a = factOf(*r, "alloc");
    for (const char* key : {"reserve_per_s", "commit_per_s", "release_per_s", "distinct_threads"})
        if (const auto it = a->find(key); it != a->end() && it->is_number()) t.numbers[key] = it->get<double>();
    const double rate = a->value("commit_per_s", 0.0) + a->value("release_per_s", 0.0);
    t.value = rate >= 100 ? "busy" : "quiet";
    t.sources.push_back({'K', "memory requests", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

Trait paging(const Inputs& in) {
    auto t = make("paging", Group::Memory);
    const auto* r = latestWith(in, [](const Recording& x) { return x.hardFaults.has_value(); });
    const auto* g = latestWithFact(in, "gpu_paging");
    const bool gpuOk = g && factOf(*g, "gpu_paging")->value("status", std::string()) == "ok";
    if (!r && !gpuOk) return unknown(std::move(t), anyDetailed(in) ? Why::NotReported : Why::NeedsAdministrator);
    if (r) {
        t.numbers["hard_faults"] = *r->hardFaults;
        t.sources.push_back({'K', "pages read back from disk", r->sessionId, {}});
    }
    if (gpuOk) {
        t.numbers["gpu_bytes"] = factOf(*g, "gpu_paging")->value("bytes", 0.0);
        t.sources.push_back({'K', "graphics memory moved", g->sessionId, {}});
    }
    t.value = (r && *r->hardFaults >= 1000) || (gpuOk && t.numbers["gpu_bytes"] >= 64 * kMiB) ? "paging" : "little";
    t.level = Level::Observed;
    return t;
}

Trait gpuMemory(const Inputs& in) {
    auto t = make("gpu_memory", Group::Memory);
    const auto* r = latestWith(in, [](const Recording& x) { return x.vramPeak.has_value(); });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    t.numbers["peak_bytes"] = *r->vramPeak;
    if (r->vramCapacity && *r->vramCapacity > 0) {
        t.numbers["capacity_bytes"] = *r->vramCapacity;
        t.value = *r->vramPeak >= 0.9 * *r->vramCapacity ? "tight" : "headroom";
    } else {
        t.value = "measured";
    }
    t.sources.push_back({'S', "graphics memory of the game", r->sessionId, {}});
    t.level = Level::Observed;
    confirm(in, t, "vram");
    return t;
}

// ---- loading ----

Trait streaming(const Inputs& in) {
    auto t = make("streaming", Group::Loading);
    const auto* r = latestWith(in, [](const Recording& x) { return x.seconds >= 60 && x.readBytesEarly && x.readBytesLater; });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    const double total = *r->readBytesEarly + *r->readBytesLater;
    t.numbers["early_bytes"] = *r->readBytesEarly;
    t.numbers["later_bytes"] = *r->readBytesLater;
    if (total < 50 * kMiB) t.value = "little";
    else t.value = *r->readBytesLater >= 0.25 * total && *r->readBytesLater >= 100 * kMiB ? "streams" : "loads_ahead";
    t.sources.push_back({'S', "bytes the game read over time", r->sessionId, {}});
    if (const auto* k = latestWithFact(in, "file_io"))
        for (const auto& c : factOf(*k, "file_io")->value("categories", nlohmann::json::array()))
            if (c.value("category", std::string()) == "game" && c.value("read_bytes", 0.0) > 0)
                t.sources.push_back({'K', "reads of the game's data files", k->sessionId, {}});
    t.level = judged(t);
    confirm(in, t, "loading");
    return t;
}

Trait loadingTechnology(const Inputs& in) {
    auto t = make("loading_technology", Group::Loading);
    const auto modules = loadedModules(in);
    for (const auto& m : modules.list)
        if (contains(m.name, "dstorage") || contains(m.name, "oo2core")) {
            addOnce(t.names, m.name);
            t.sources.push_back({'K', m.name, modules.recording->sessionId, {}});
        }
    const bool loaded = !t.names.empty();
    for (const auto& f : in.files) {
        const std::string id = lower(f.ruleId);
        if (id != "io.dstorage" && id != "io.archives" && id.rfind("sig.io.", 0) != 0) continue;
        addOnce(t.names, f.label);
        t.sources.push_back({'F', f.module.empty() ? f.source : f.module, {}, f.ruleId});
    }
    if (t.names.empty()) {
        if (!in.inspected) return unknown(std::move(t), Why::NotInspected);
        if (in.encryptedCode) return unknown(std::move(t), Why::EncryptedCode);
        t.value = "none_found";
        t.sources.push_back({'F', "no matching library or name", {}, {}});
        t.level = Level::Possible;
        return t;
    }
    t.value = loaded ? "loaded" : "present";
    t.level = loaded ? Level::Observed : Level::Possible;
    return t;
}

Trait shaderCompile(const Inputs& in) {
    auto t = make("shader_compilation", Group::Loading);
    const auto* r = latestWith(in, [](const Recording& x) { return x.observed.shaderCacheBytesGrown.has_value(); });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    const double grown = *r->observed.shaderCacheBytesGrown;
    t.numbers["cache_growth_bytes"] = grown;
    t.value = grown >= kMiB ? "during_play" : "not_seen";
    t.sources.push_back({'S', "driver shader cache growth", r->sessionId, {}});
    if (const auto* k = latestWithFact(in, "file_io"))
        for (const auto& c : factOf(*k, "file_io")->value("categories", nlohmann::json::array()))
            if (c.value("category", std::string()) == "shader_cache") {
                const bool wrote = c.value("write_bytes", 0.0) >= kMiB;
                ((wrote == (t.value == "during_play")) ? t.sources : t.against)
                    .push_back({'K', "the game's own shader cache writes", k->sessionId, {}});
            }
    t.level = judged(t);
    confirm(in, t, "shader");
    return t;
}

// ---- pacing ----

Trait framesShown(const Inputs& in) {
    auto t = make("frames_shown", Group::Pacing);
    const auto* r = latestWith(in, [](const Recording& x) { return x.drawnFps && x.shownFps; });
    if (!r) return unknown(std::move(t), in.recordings.empty() ? Why::NotRecorded : Why::NotReported);
    t.numbers["drawn_fps"] = *r->drawnFps;
    t.numbers["shown_fps"] = *r->shownFps;
    t.value = *r->shownFps < 0.9 * *r->drawnFps ? "fewer_shown" : "all_shown";
    t.sources.push_back({'P', "frames drawn and shown", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

Trait queueDepth(const Inputs& in) {
    auto t = make("time_to_screen", Group::Pacing);
    const auto* r = latestWith(in, [](const Recording& x) { return x.untilDisplayedMs || x.gpuLatencyMs || x.pcLatencyMs; });
    if (!r) return unknown(std::move(t), in.recordings.empty() ? Why::NotRecorded : Why::NotReported);
    if (r->untilDisplayedMs) t.numbers["until_shown_ms"] = *r->untilDisplayedMs;
    if (r->gpuLatencyMs) t.numbers["gpu_latency_ms"] = *r->gpuLatencyMs;
    if (r->inPresentMs) t.numbers["in_present_ms"] = *r->inPresentMs;
    if (r->pcLatencyMs) t.numbers["pc_latency_ms"] = *r->pcLatencyMs;
    if (r->untilDisplayedMs && r->drawnFps && *r->drawnFps > 0)
        t.numbers["frames_ahead"] = *r->untilDisplayedMs * *r->drawnFps / 1000.0;
    t.value = "measured";
    t.sources.push_back({'P', "time from drawing to the screen", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

Trait smoothness(const Inputs& in) {
    auto t = make("smoothness", Group::Pacing);
    const auto* r = latestWith(in, [](const Recording& x) { return x.animationErrorMs.has_value(); });
    if (!r) return unknown(std::move(t), in.recordings.empty() ? Why::NotRecorded : Why::NotReported);
    t.numbers["animation_error_ms"] = *r->animationErrorMs;
    t.value = "measured";
    t.sources.push_back({'P', "animation error", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

Trait displayMode(const Inputs& in) {
    auto t = make("display_mode", Group::Pacing);
    const auto* r = latestWith(in, [](const Recording& x) { return !x.observed.displays.empty(); });
    if (!r) return unknown(std::move(t), Why::NotRecorded);
    const auto& d = r->observed.displays.back();
    t.numbers["width"] = d.width;
    t.numbers["height"] = d.height;
    t.numbers["refresh_hz"] = d.refreshHz;
    if (d.maxRefreshHz) t.numbers["max_refresh_hz"] = *d.maxRefreshHz;
    if (d.hdr) t.numbers["hdr"] = *d.hdr ? 1 : 0;
    t.value = d.maxRefreshHz && *d.maxRefreshHz > d.refreshHz + 2 ? "below_maximum" : "current";
    t.sources.push_back({'D', "screen mode under the game window", r->sessionId, {}});
    t.level = Level::Observed;
    return t;
}

// ---- libraries and protection ----

Trait middleware(const Inputs& in) {
    auto t = make("middleware", Group::Libraries);
    const auto modules = loadedModules(in);
    for (const auto& m : modules.list)
        if (m.role == "audio" || m.role == "physics" || m.role == "video" || m.role == "scripting") {
            addOnce(t.names, m.name);
            t.sources.push_back({'K', m.name, modules.recording->sessionId, {}});
        }
    const bool loaded = !t.names.empty();
    for (const auto& f : in.files) {
        const std::string id = lower(f.ruleId);
        if (f.area != "audio" && id.rfind("sig.runtime.", 0) != 0 && id != "runtime.physx" && id != "runtime.bink") continue;
        addOnce(t.names, f.label);
        t.sources.push_back({'F', f.module.empty() ? f.source : f.module, {}, f.ruleId});
    }
    if (t.names.empty()) {
        if (!in.inspected) return unknown(std::move(t), Why::NotInspected);
        if (in.encryptedCode) return unknown(std::move(t), Why::EncryptedCode);
        t.value = "none_found";
        t.sources.push_back({'F', "no matching library or name", {}, {}});
        t.level = Level::Possible;
        return t;
    }
    t.value = "found";
    t.level = loaded ? Level::Observed : Level::Possible;
    return t;
}

Trait overlays(const Inputs& in) {
    auto t = make("foreign_code", Group::Libraries);
    const auto modules = loadedModules(in);
    if (!modules.recording) return unknown(std::move(t), Why::NeedsAdministrator);
    for (const auto& m : modules.list)
        if (m.role == "overlay" || m.role == "capture_tool") addOnce(t.names, m.name);
    t.value = t.names.empty() ? "none_found" : "found";
    t.sources.push_back({'K', "libraries loaded into the game", modules.recording->sessionId, {}});
    t.level = Level::Observed;
    if (!t.names.empty()) confirm(in, t, "interference");
    return t;
}

Trait protection(const Inputs& in) {
    auto t = make("protection", Group::Protection);
    if (!in.inspected) return unknown(std::move(t), Why::NotInspected);
    for (const auto& f : in.files)
        if (f.area == "anti_cheat" || f.area == "protection") {
            addOnce(t.names, f.label);
            t.sources.push_back({'F', f.module.empty() ? f.source : f.module, {}, f.ruleId});
        }
    if (in.encryptedCode) t.value = "encrypted_code";
    else if (in.antiCheat) t.value = "anti_cheat";
    else t.value = t.names.empty() ? "none_found" : "markers";
    if (t.sources.empty()) t.sources.push_back({'F', "no protection marker", {}, {}});
    t.level = Level::Observed;
    return t;
}

}  // namespace

std::vector<Trait> evaluate(const Inputs& in) {
    return {graphicsApi(in),
            windowMode(in),
            vsync(in),
            variableRefresh(in),
            frameCap(in),
            technology(in, "upscaler", "upscaler", "upscaler"),
            technology(in, "frame_generation", "frame_generation", "frame_generation"),
            gpuWork(in),
            busyThread(in),
            workerThreads(in),
            threadRoles(in),
            engineBusiest(in),
            wakePairs(in),
            coreMovement(in),
            sampleShares(in, "processor_time", "roles", "role"),
            sampleShares(in, "busy_code", "modules", "name"),
            hotCode(in),
            reserveUpFront(in),
            growthPattern(in),
            reuse(in),
            allocationChurn(in),
            paging(in),
            gpuMemory(in),
            streaming(in),
            loadingTechnology(in),
            shaderCompile(in),
            framesShown(in),
            queueDepth(in),
            smoothness(in),
            displayMode(in),
            middleware(in),
            overlays(in),
            protection(in)};
}

}  // namespace ludoris::analysis::traits
