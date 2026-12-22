#include "adapter_attribution.h"

#include <algorithm>
#include <cstdio>

namespace ludoris::capture {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

bool parseHex(std::string_view s, std::size_t maxDigits, std::uint64_t& out) {
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    if (s.empty() || s.size() > maxDigits) return false;
    std::uint64_t v = 0;
    for (const char c : s) {
        unsigned d = 0;
        if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a') + 10;
        else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A') + 10;
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

bool parseDecimal(std::string_view s, std::uint32_t& out) {
    if (s.empty() || s.size() > 10) return false;
    std::uint64_t v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + static_cast<unsigned>(c - '0');
    }
    if (v > 0xFFFFFFFFULL) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

std::vector<std::string_view> splitUnderscore(std::string_view s) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == '_') {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return parts;
}

// tokens[at], tokens[at+1] are "0x<hi>" and "0x<lo>" (8 hex digits at most each).
std::optional<std::string> luidFromTokens(const std::vector<std::string_view>& tokens, std::size_t at) {
    if (at + 1 >= tokens.size()) return std::nullopt;
    std::uint64_t hi = 0, lo = 0;
    if (!parseHex(tokens[at], 8, hi) || !parseHex(tokens[at + 1], 8, lo)) return std::nullopt;
    return formatCanonicalLuid((hi << 32) | lo);
}

}  // namespace

std::string vendorName(unsigned vendorId) {
    switch (vendorId) {
        case 0x10DE: return "nvidia";
        case 0x1002: return "amd";
        case 0x8086: return "intel";
        case 0x1414: return "microsoft";
        default: return "unknown";
    }
}

std::string formatCanonicalLuid(std::uint64_t value) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(value));
    return buf;
}

std::optional<std::string> canonicalLuid(std::string_view text) {
    text = trim(text);
    if (text.starts_with("luid_")) text.remove_prefix(5);
    if (text.empty()) return std::nullopt;
    if (text.find('_') != std::string_view::npos) {
        const auto tokens = splitUnderscore(text);
        if (tokens.size() != 2) return std::nullopt;
        return luidFromTokens(tokens, 0);
    }
    std::uint64_t v = 0;
    if (!parseHex(text, 16, v)) return std::nullopt;
    return formatCanonicalLuid(v);
}

std::string pdhLuidToken(std::string_view canonical) {
    const auto c = canonicalLuid(canonical);
    if (!c) return {};
    std::uint64_t v = 0;
    parseHex(*c, 16, v);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "0x%08X_0x%08X", static_cast<unsigned>(v >> 32), static_cast<unsigned>(v & 0xFFFFFFFFu));
    return buf;
}

std::string normalizeEngineType(std::string_view engineType) {
    std::string out;
    bool pendingSeparator = false;
    for (const char c : engineType) {
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!alnum) {
            pendingSeparator = !out.empty();
            continue;
        }
        if (pendingSeparator) out.push_back('_');
        pendingSeparator = false;
        out.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

bool isAttributionEngine(std::string_view t) {
    return t == "3d" || t == "high_priority_3d" || t == "highpriority3d" || t.starts_with("compute");
}

std::optional<GpuEngineInstance> parseGpuEngineInstance(std::string_view name) {
    const auto t = splitUnderscore(trim(name));
    if (t.size() < 11 || t[0] != "pid" || t[2] != "luid" || t[5] != "phys" || t[7] != "eng" || t[9] != "engtype") return std::nullopt;
    GpuEngineInstance r;
    if (!parseDecimal(t[1], r.pid) || !parseDecimal(t[6], r.phys) || !parseDecimal(t[8], r.engine)) return std::nullopt;
    const auto luid = luidFromTokens(t, 3);
    if (!luid) return std::nullopt;
    r.luid = *luid;
    for (std::size_t i = 10; i < t.size(); ++i) {
        if (i > 10) r.engineType.push_back('_');
        r.engineType.append(t[i]);
    }
    if (r.engineType.empty()) return std::nullopt;
    return r;
}

std::optional<GpuProcessMemoryInstance> parseGpuProcessMemoryInstance(std::string_view name) {
    const auto t = splitUnderscore(trim(name));
    if (t.size() != 7 || t[0] != "pid" || t[2] != "luid" || t[5] != "phys") return std::nullopt;
    GpuProcessMemoryInstance r;
    if (!parseDecimal(t[1], r.pid) || !parseDecimal(t[6], r.phys)) return std::nullopt;
    const auto luid = luidFromTokens(t, 3);
    if (!luid) return std::nullopt;
    r.luid = *luid;
    return r;
}

std::optional<std::string> parseGpuAdapterMemoryInstance(std::string_view name) {
    const auto t = splitUnderscore(trim(name));
    if (t.size() != 5 || t[0] != "luid" || t[3] != "phys") return std::nullopt;
    std::uint32_t phys = 0;
    if (!parseDecimal(t[4], phys)) return std::nullopt;
    return luidFromTokens(t, 1);
}

// ---- state machine --------------------------------------------------------------------------------------------------------

std::string_view toString(AttributionStatus s) {
    switch (s) {
        case AttributionStatus::Pending: return "pending";
        case AttributionStatus::Verified: return "verified";
        case AttributionStatus::Mismatch: return "mismatch";
        case AttributionStatus::NotNvidia: return "not_nvidia";
        case AttributionStatus::Ambiguous: return "ambiguous";
    }
    return "pending";
}

AdapterAttribution::AdapterAttribution(std::vector<AdapterIdentity> adapters, std::string selectedAdapterKey, AttributionOptions options)
    : adapters_(std::move(adapters)), selectedKey_(std::move(selectedAdapterKey)), options_(options) {
    if (options_.minConsecutiveActiveTicks < 1) options_.minConsecutiveActiveTicks = 1;
    if (options_.reevaluateEveryTicks < 1) options_.reevaluateEveryTicks = 1;
}

const AdapterIdentity* AdapterAttribution::findAdapter(const std::string& luid) const {
    for (const auto& a : adapters_)
        if (a.luid == luid) return &a;
    return nullptr;
}

const AdapterIdentity* AdapterAttribution::selectedAdapter() const {
    for (const auto& a : adapters_)
        if (a.adapterKey == selectedKey_) return &a;
    return nullptr;
}

std::optional<AttributionUpdate> AdapterAttribution::observe(ElapsedNs at, const std::vector<EngineActivity>& engines) {
    ++ticks_;
    // Sum duplicates (the caller normally passes one entry per luid and engine type).
    std::map<std::pair<std::string, std::string>, double> perGroup;
    for (const auto& e : engines) perGroup[{e.luid, e.engineType}] += e.percent;

    std::map<std::string, bool> activeNow;
    for (const auto& [key, percent] : perGroup) {
        auto& ls = luids_[key.first];
        auto& es = ls.engines[key.second];
        es.peak = std::max(es.peak, percent);
        es.sum += percent;
        const bool active = percent > options_.activeThresholdPercent;
        if (active) ++es.ticksActive;
        if (active && isAttributionEngine(key.second)) activeNow[key.first] = true;
    }
    for (auto& [luid, ls] : luids_) {
        if (activeNow.contains(luid)) {
            ++ls.ticksActive;
            ++ls.streak;
            ls.maxStreak = std::max(ls.maxStreak, ls.streak);
        } else {
            ls.streak = 0;
        }
    }

    bool decide = false;
    if (decidedAtTick_ < 0) {
        for (const auto& [luid, ls] : luids_)
            if (ls.maxStreak >= options_.minConsecutiveActiveTicks) decide = true;
        if (decide) decidedAtTick_ = ticks_;
    } else if ((ticks_ - decidedAtTick_) % options_.reevaluateEveryTicks == 0) {
        decide = true;
    }
    if (!decide) return std::nullopt;

    const Decision d = evaluate(false);
    if (d.status == status_) return std::nullopt;
    status_ = d.status;
    return AttributionUpdate{d.status, buildEvidence(d, at, false)};
}

AttributionUpdate AdapterAttribution::finalize(ElapsedNs at) {
    const Decision d = evaluate(true);
    status_ = d.status;
    return AttributionUpdate{d.status, buildEvidence(d, at, true)};
}

AdapterAttribution::Decision AdapterAttribution::evaluate(bool final) const {
    std::vector<std::string> active;
    for (const auto& [luid, ls] : luids_)
        if (ls.maxStreak >= options_.minConsecutiveActiveTicks) active.push_back(luid);
    bool provisional = false;
    if (active.empty() && final) {
        for (const auto& [luid, ls] : luids_)
            if (ls.ticksActive >= 1) active.push_back(luid);
        provisional = !active.empty();
    }
    Decision d;
    if (active.empty()) {
        if (final) {
            d.status = AttributionStatus::Ambiguous;
            d.reason = ticks_ == 0 ? "no GPU engine measurements were available for the process, so the rendering adapter is unknown"
                                   : "no 3D or compute GPU activity was observed for the process, so the rendering adapter is unknown";
        } else {
            d.status = AttributionStatus::Pending;
            d.reason = "waiting for " + std::to_string(options_.minConsecutiveActiveTicks) + " consecutive ticks of 3D or compute activity";
        }
        return d;
    }

    const AdapterIdentity* selected = selectedAdapter();
    const std::string suffix = provisional ? " (short activity, fewer than " + std::to_string(options_.minConsecutiveActiveTicks) +
                                                 " consecutive ticks)"
                                           : "";
    const bool selectedActive = selected && std::find(active.begin(), active.end(), selected->luid) != active.end();
    if (selectedActive) {
        if (active.size() == 1) {
            d.status = AttributionStatus::Verified;
            d.reason = "the process used 3D or compute only on the selected NVIDIA adapter" + suffix;
        } else {
            d.status = AttributionStatus::Ambiguous;
            d.reason = "the process used 3D or compute on the selected adapter and on " + std::to_string(active.size() - 1) +
                       " other adapter(s)" + suffix;
        }
        return d;
    }
    bool otherNvidia = false;
    bool unknown = false;
    for (const auto& luid : active) {
        const AdapterIdentity* a = findAdapter(luid);
        if (!a) unknown = true;
        else if (a->isNvidia) otherNvidia = true;
    }
    if (otherNvidia) {
        d.status = AttributionStatus::Mismatch;
        d.reason = "the process used 3D or compute on an NVIDIA adapter other than the selected one" + suffix;
    } else if (unknown) {
        d.status = AttributionStatus::Ambiguous;
        d.reason = "the process used an adapter that the inventory does not know, so it cannot be attributed" + suffix;
    } else {
        d.status = AttributionStatus::NotNvidia;
        d.reason = "the process used 3D or compute only on non-NVIDIA adapters" + suffix;
    }
    return d;
}

nlohmann::json AdapterAttribution::buildEvidence(const Decision& d, ElapsedNs at, bool final) const {
    using nlohmann::json;
    const AdapterIdentity* selected = selectedAdapter();
    json ev = json::object();
    ev["status"] = std::string(toString(d.status));
    ev["reason"] = d.reason;
    ev["final"] = final;
    ev["evaluated_at_ns"] = at.value;
    ev["ticks_observed"] = ticks_;
    ev["selected_adapter_key"] = selectedKey_;
    ev["selected_luid"] = selected ? json(selected->luid) : json(nullptr);
    ev["min_consecutive_active_ticks"] = options_.minConsecutiveActiveTicks;
    ev["reevaluate_every_ticks"] = options_.reevaluateEveryTicks;

    json list = json::array();
    for (const auto& [luid, ls] : luids_) {
        const AdapterIdentity* a = findAdapter(luid);
        json item = json::object();
        item["luid"] = luid;
        item["adapter_key"] = a ? json(a->adapterKey) : json(nullptr);
        item["vendor"] = a ? vendorName(a->vendorId) : std::string("unknown");
        item["vendor_id"] = a ? json(a->vendorId) : json(nullptr);
        item["name"] = a ? json(a->name) : json(nullptr);
        item["selected"] = selected && selected->luid == luid;
        item["confirmed_active"] = ls.maxStreak >= options_.minConsecutiveActiveTicks;
        item["ticks_active"] = ls.ticksActive;
        item["max_consecutive_active_ticks"] = ls.maxStreak;
        json engines = json::array();
        for (const auto& [type, es] : ls.engines) {
            json e = json::object();
            e["engine_type"] = type;
            e["counts_for_attribution"] = isAttributionEngine(type);
            e["peak_percent"] = es.peak;
            e["avg_percent"] = ticks_ > 0 ? es.sum / ticks_ : 0.0;
            e["ticks_active"] = es.ticksActive;
            engines.push_back(std::move(e));
        }
        item["engines"] = std::move(engines);
        list.push_back(std::move(item));
    }
    ev["adapters_seen"] = std::move(list);

    json known = json::array();
    for (const auto& a : adapters_)
        known.push_back(json{{"luid", a.luid}, {"adapter_key", a.adapterKey}, {"vendor", vendorName(a.vendorId)}, {"name", a.name}});
    ev["adapters_known"] = std::move(known);
    return ev;
}

}  // namespace ludoris::capture
