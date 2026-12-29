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
