#include "observations.h"

#include <algorithm>
#include <map>

namespace ludoris::analysis {

namespace {

template <class T>
std::optional<T> number(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) return std::nullopt;
    return it->get<T>();
}

std::string text(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

template <class K>
std::optional<K> heaviest(const std::map<K, std::int64_t>& weights) {
    if (weights.empty()) return std::nullopt;
    return std::max_element(weights.begin(), weights.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
}

void readThreads(Observations& out) {
    std::map<int, ThreadObservation> threads;
    for (const auto& f : out.facts) {
        const auto n = number<int>(f.value, "n");
        if (f.kind == "thread" && n) {
            auto& t = threads[*n];
            t.number = *n;
            t.tid = number<std::uint32_t>(f.value, "tid").value_or(0);
            if (const auto name = text(f.value, "name"); !name.empty()) t.name = name;
            t.firstSeconds = number<double>(f.value, "first_s").value_or(0.0);
        } else if (f.kind == "thread_name" && n) {
            threads[*n].name = text(f.value, "name");
        } else if (f.kind == "thread_end" && n) {
            auto& t = threads[*n];
            t.number = *n;
            t.lastSeconds = number<double>(f.value, "last_s");
            t.cpuSeconds = number<double>(f.value, "cpu_s");
            t.peakCores = number<double>(f.value, "peak_cores");
        } else if (f.kind == "thread_sampling") {
            const auto status = text(f.value, "status");
            out.threadsSampled = status == "ok";
            if (!out.threadsSampled) out.threadSamplingNote = text(f.value, "reason");
            out.peakThreadCount = number<int>(f.value, "threads_peak");
        }
    }
    for (auto& [n, t] : threads) out.threads.push_back(std::move(t));
}

void readDisplays(Observations& out) {
    for (const auto& f : out.facts) {
        if (f.kind != "display") continue;
        DisplayObservation d;
        d.atSeconds = number<double>(f.value, "at_s").value_or(0.0);
        d.width = number<int>(f.value, "width").value_or(0);
        d.height = number<int>(f.value, "height").value_or(0);
        d.refreshHz = number<double>(f.value, "refresh_hz").value_or(0.0);
        if (const auto it = f.value.find("hdr"); it != f.value.end() && it->is_boolean()) d.hdr = it->get<bool>();
        d.maxRefreshHz = number<double>(f.value, "max_refresh_hz");
        out.displays.push_back(d);
    }
}

// Growth is only known for a cache measured completely at both ends.
void readShaderCaches(Observations& out) {
    std::map<std::string, std::pair<std::int64_t, std::int64_t>> start, end;   // id -> bytes, files
    for (const auto& f : out.facts) {
        if (f.kind != "shader_cache") continue;
        auto& side = text(f.value, "when") == "end" ? end : start;
        const auto caches = f.value.find("caches");
        if (caches == f.value.end() || !caches->is_array()) continue;
        for (const auto& c : *caches) {
            if (c.value("truncated", false)) continue;
            side[text(c, "id")] = {number<std::int64_t>(c, "bytes").value_or(0), number<std::int64_t>(c, "files").value_or(0)};
        }
    }
    for (const auto& [id, after] : end) {
        const auto before = start.find(id);
        if (before == start.end()) continue;
        out.shaderCacheBytesGrown = out.shaderCacheBytesGrown.value_or(0.0) +
                                    static_cast<double>(std::max<std::int64_t>(0, after.first - before->second.first));
        out.shaderCacheFilesAdded = out.shaderCacheFilesAdded.value_or(0) +
                                    std::max<std::int64_t>(0, after.second - before->second.second);
    }
}

// The objects of an array member, if it is one.
std::vector<nlohmann::json> objects(const nlohmann::json& j, const char* key) {
    std::vector<nlohmann::json> out;
    const auto it = j.find(key);
    if (it == j.end() || !it->is_array()) return out;
    for (const auto& e : *it)
        if (e.is_object()) out.push_back(e);
    return out;
}

double real(const nlohmann::json& j, const char* key) { return number<double>(j, key).value_or(0.0); }

bool flag(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}

// Call after readThreads: a thread the trace did not name takes its sampled name or number.
void readDetail(Observations& out) {
    const auto wakeName = [&](const nlohmann::json& pair, const char* nameKey, const char* tidKey) {
        std::string name = text(pair, nameKey);
        const auto tid = number<std::uint32_t>(pair, tidKey);
        if (!tid || name != "thread " + std::to_string(*tid)) return name;
        for (const auto& t : out.threads)
            if (t.tid == *tid) return t.name.empty() ? "thread " + std::to_string(t.number) : t.name;
        return name;
    };
    for (const auto& f : out.facts) {
        const auto& v = f.value;
        if (!v.is_object()) continue;
        if (f.kind == "modules_summary") {
            out.moduleStatus = text(v, "status");
            out.moduleNote = text(v, "reason");
            out.modulesLoaded = number<int>(v, "loaded");
            out.modulesUnrecognized = number<int>(v, "unrecognized");
        } else if (f.kind == "module") {
            out.modules.push_back({text(v, "name"), text(v, "role"), real(v, "at_s"), flag(v, "in_game_folder"), flag(v, "at_start")});
        } else if (f.kind == "cpu_samples") {
            CpuSampleSummary s;
            s.total = number<std::int64_t>(v, "total").value_or(0);
            s.gameShare = real(v, "game_share");
            s.codeFile = text(v, "code_file");
            for (const auto& r : objects(v, "roles")) s.roles.push_back({text(r, "role"), real(r, "share")});
            for (const auto& m : objects(v, "modules")) s.modules.push_back({text(m, "name"), text(m, "role"), real(m, "share")});
            for (const auto& x : objects(v, "functions"))
                s.functions.push_back({number<std::uint32_t>(x, "rva").value_or(0), real(x, "share")});
            out.cpuSamples = std::move(s);
        } else if (f.kind == "alloc") {
            AllocationSummary a;
            a.reservePerSecond = real(v, "reserve_per_s");
            a.commitPerSecond = real(v, "commit_per_s");
            a.releasePerSecond = real(v, "release_per_s");
            a.reservedBytes = real(v, "reserved_bytes");
            a.committedBytes = real(v, "committed_bytes");
            a.distinctThreads = number<int>(v, "distinct_threads").value_or(0);
            for (const auto& s : objects(v, "sizes")) a.sizes.push_back({number<std::int64_t>(s, "up_to_bytes").value_or(0), real(s, "share")});
            out.allocations = std::move(a);
        } else if (f.kind == "wake_pairs") {
            out.wakePairs.clear();
            for (const auto& p : objects(v, "pairs"))
                out.wakePairs.push_back({wakeName(p, "from", "from_tid"), wakeName(p, "to", "to_tid"), real(p, "per_s"), real(p, "share")});
        } else if (f.kind == "etw_threads") {
            out.coreGroups = number<int>(v, "core_groups");
            out.tracedThreads.clear();
            for (const auto& t : objects(v, "threads"))
                out.tracedThreads.push_back({number<std::uint32_t>(t, "tid").value_or(0), text(t, "name"), text(t, "module"),
                                             number<int>(t, "group").value_or(0), number<std::int64_t>(t, "moves").value_or(0), real(t, "cpu_ms")});
        } else if (f.kind == "file_io") {
            out.fileCategories.clear();
            for (const auto& c : objects(v, "categories"))
                out.fileCategories.push_back({text(c, "category"), real(c, "read_bytes"), real(c, "write_bytes"),
                                              number<std::int64_t>(c, "reads").value_or(0)});
            out.unbufferedShare = number<double>(v, "unbuffered_share");
        } else if (f.kind == "gpu_paging") {
            out.gpuPaging = GpuPaging{text(v, "status"), number<double>(v, "bytes"), text(v, "reason")};
        }
    }
}

Result<std::optional<PresentationSummary>> readPresentation(storage::Connection& db, std::int64_t streamSid) {
    LUDORIS_TRY(st, db.prepare("SELECT present_mode, sync_interval, allows_tearing, present_flags, last_seq - first_seq + 1 "
                               "FROM stream_present_modes WHERE stream_sid = ?;"));
    st.value().bind(1, streamSid);
    std::map<std::string, std::int64_t> modes;
    std::map<int, std::int64_t> intervals, tearing;
    std::map<std::uint32_t, std::int64_t> flags;
    std::int64_t total = 0;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        const std::int64_t frames = st.value().i64(4);
        const std::string mode = st.value().text(0);
        if (mode != "unknown") {
            modes[mode] += frames;
            total += frames;
        }
        if (const auto v = st.value().optI64(1)) intervals[static_cast<int>(*v)] += frames;
        if (const auto v = st.value().optI64(2)) tearing[static_cast<int>(*v)] += frames;
        if (const auto v = st.value().optI64(3)) flags[static_cast<std::uint32_t>(*v)] += frames;
    }
    if (total == 0 && intervals.empty()) return std::optional<PresentationSummary>();
    PresentationSummary p;
    if (const auto mode = heaviest(modes)) {
        p.mode = parseEnum<PresentModeKind>(*mode).value_or(PresentModeKind::Unknown);
        p.share = static_cast<double>(modes[*mode]) / static_cast<double>(total);
    }
    p.syncInterval = heaviest(intervals);
    if (const auto t = heaviest(tearing)) p.allowsTearing = *t != 0;
    p.flags = heaviest(flags);
    return std::optional<PresentationSummary>(p);
}

}  // namespace

Result<Observations> loadObservations(storage::Connection& db, const SessionId& session, std::optional<std::int64_t> streamSid) {
    Observations out;
    LUDORIS_TRY(facts, storage::facts::forSession(db, session));
    out.facts = std::move(facts.value());
    readThreads(out);
    readDisplays(out);
    readShaderCaches(out);
    readDetail(out);
    if (streamSid) {
        LUDORIS_TRY(presentation, readPresentation(db, *streamSid));
        out.presentation = presentation.value();
    }
    return out;
}

std::string windowModeText(PresentModeKind mode) {
    switch (mode) {
        case PresentModeKind::HardwareLegacyFlip:
        case PresentModeKind::HardwareLegacyCopy: return "in exclusive full screen";
        case PresentModeKind::HardwareIndependentFlip: return "full screen or borderless, with frames sent straight to the screen";
        case PresentModeKind::HardwareComposedIndependentFlip: return "borderless or in a window, shown through a hardware overlay";
        case PresentModeKind::ComposedFlip:
        case PresentModeKind::ComposedCopyGpuGdi:
        case PresentModeKind::ComposedCopyCpuGdi:
        case PresentModeKind::ComposedAtlas: return "in a window or borderless, composed by the Windows desktop";
        default: return {};
    }
}

std::optional<bool> vsyncOf(const PresentationSummary& p) {
    if (!p.syncInterval) return std::nullopt;
    return *p.syncInterval > 0;
}

}  // namespace ludoris::analysis
