#include "preferences.h"

#include "../platform/qpc.h"
#include "repositories.h"

#include <algorithm>
#include <charconv>

namespace ludoris::storage {

namespace {

constexpr std::int64_t kMiB = 1024LL * 1024LL;

PrefDef intPref(std::string key, std::string group, std::int64_t def, std::int64_t lo, std::int64_t hi, std::string desc) {
    PrefDef d;
    d.key = std::move(key);
    d.group = std::move(group);
    d.type = PrefType::Int;
    d.defaultValue = def;
    d.min = lo;
    d.max = hi;
    d.description = std::move(desc);
    return d;
}
PrefDef boolPref(std::string key, std::string group, bool def, std::string desc) {
    PrefDef d;
    d.key = std::move(key);
    d.group = std::move(group);
    d.type = PrefType::Bool;
    d.defaultValue = def;
    d.description = std::move(desc);
    return d;
}
PrefDef enumPref(std::string key, std::string group, std::string def, std::vector<std::string> allowed, std::string desc) {
    PrefDef d;
    d.key = std::move(key);
    d.group = std::move(group);
    d.type = PrefType::Enum;
    d.defaultValue = std::move(def);
    d.allowed = std::move(allowed);
    d.description = std::move(desc);
    return d;
}
PrefDef stringPref(std::string key, std::string group, std::int64_t maxLen, std::string desc) {
    PrefDef d;
    d.key = std::move(key);
    d.group = std::move(group);
    d.type = PrefType::String;
    d.defaultValue = "";
    d.max = maxLen;
    d.description = std::move(desc);
    return d;
}
PrefDef nullableStringPref(std::string key, std::string group, std::int64_t maxLen, std::string desc) {
    PrefDef d;
    d.key = std::move(key);
    d.group = std::move(group);
    d.type = PrefType::NullableString;
    d.defaultValue = nullptr;
    d.max = maxLen;
    d.description = std::move(desc);
    return d;
}

std::vector<std::string> enumNames(std::initializer_list<std::string_view> names) {
    std::vector<std::string> out;
    for (auto n : names) out.emplace_back(n);
    return out;
}

Error invalid(const PrefDef& def, const std::string& why) {
    return makeError(ErrorCode::ValidationFailed, Subsystem::Storage,
                     "The value for '" + def.key + "' is not allowed: " + why + ".", def.key, false);
}

nlohmann::json constraintsOf(const PrefDef& d) {
    nlohmann::json c = nlohmann::json::object();
    switch (d.type) {
        case PrefType::Bool: c["type"] = "bool"; break;
        case PrefType::Int: c["type"] = "int"; break;
        case PrefType::String: c["type"] = "string"; break;
        case PrefType::Enum: c["type"] = "enum"; break;
        case PrefType::NullableString: c["type"] = "string_or_null"; break;
    }
    if (d.min) c["min"] = *d.min;
    if (d.max) c["max"] = *d.max;
    if (!d.allowed.empty()) c["allowed"] = d.allowed;
    return c;
}

PrefEntry defaultEntry(const PrefDef& d) {
    PrefEntry e;
    e.key = d.key;
    e.group = d.group;
    e.value = d.defaultValue;
    e.defaultValue = d.defaultValue;
    e.description = d.description;
    e.constraints = constraintsOf(d);
    return e;
}

}  // namespace

const std::vector<PrefDef>& preferenceDefinitions() {
    static const std::vector<PrefDef> defs = [] {
        std::vector<PrefDef> v;
        v.push_back(enumPref("layout.view", "layout", "grid", enumNames({"grid", "list"}), "Game library layout"));
        v.push_back(enumPref("layout.sort", "layout", "recent_activity",
                             enumNames({"recent_activity", "name", "avg_fps", "one_pct_low", "last_capture"}), "Game library sort order"));
        v.push_back(enumPref("layout.filter", "layout", "all",
                             enumNames({"all", "with_reports", "inspected", "added_only", "missing"}), "Game library filter"));
        v.push_back(stringPref("layout.search", "layout", 256, "Game library search text"));
        v.push_back(enumPref("ui.hardware_view", "layout", "3d", enumNames({"3d", "list"}), "How My hardware shows the PC"));
        v.push_back(intPref("capture.sample_interval_ms", "capture", 1000, 250, 5000, "Hardware sensor sampling interval (ms)"));
        v.push_back(intPref("capture.record_limit_s", "capture", 0, 60, 7200, "Maximum recording length (seconds; 0 = until the game closes)"));
        v.back().zeroMeansNone = true;
        v.push_back(intPref("capture.arm_timeout_s", "capture", 600, 60, 3600, "How long an armed capture waits for the game (seconds)"));
        v.push_back(intPref("capture.spool_max_bytes", "capture", 2048 * kMiB, 32 * kMiB, 4096 * kMiB, "Capture spool size limit (bytes)"));
        v.push_back(boolPref("capture.sample_threads", "capture", true, "Record the game's thread names and processor use"));
        v.push_back(boolPref("capture.pc_latency", "capture", true, "Record PC Latency from games that report it (such as with NVIDIA Reflex)"));
        v.push_back(boolPref("capture.hybrid_present", "capture", true, "Record when frames are copied between graphics cards"));
        v.push_back(intPref("capture.detailed_limit_s", "capture", 120, 30, 600, "Maximum detailed-trace length (seconds)"));
        v.push_back(boolPref("capture.retain_raw", "capture", false, "Keep raw trace/CSV files after analysis"));
        v.push_back(boolPref("privacy.save_summaries", "privacy", true, "Keep session summaries after raw data is purged"));
        v.push_back(boolPref("privacy.include_paths_in_exports", "privacy", false, "Include file paths in exports you create"));
        v.push_back(boolPref("background.start_with_windows", "background", false, "Start Ludoris with Windows"));
        v.push_back(boolPref("background.minimize_during_capture", "background", true, "Minimize Ludoris while recording"));
        v.push_back(boolPref("background.pause_analysis_during_play", "background", true, "Do not analyze while a game is being recorded"));
        v.push_back(boolPref("background.run_after_close", "background", false, "Keep running in the background after the window closes"));
        v.push_back(boolPref("background.watch_for_games", "background", false, "Record games from the library when they start"));
        v.push_back(boolPref("background.offer_new_games", "background", true,
                             "While watching, ask about a full-screen program that is not in the library"));
        v.push_back(stringPref("background.ignored_programs", "background", 16000, "Programs you said are not games (JSON list)"));
        v.push_back(boolPref("overlay.enabled", "overlay", false, "Show a small frame rate readout over the game while recording"));
        v.push_back(enumPref("overlay.rate", "overlay", "drawn", {"drawn", "shown", "both"},
                             "Which frame rate the readout shows: drawn by the game, shown on screen, or both"));
        v.push_back(enumPref("overlay.corner", "overlay", "top_left", {"top_left", "top_right", "bottom_left", "bottom_right"},
                             "Corner of the game window the readout sits in"));
        v.push_back(nullableStringPref("hardware.selected_adapter", "hardware", 128, "Preferred graphics adapter key (none = automatic)"));
        v.push_back(nullableStringPref("deep.ghidra_path", "deep", 1024, "Ghidra installation folder for deep analysis (none = not configured)"));
        v.push_back(nullableStringPref("deep.java_path", "deep", 1024, "Java (JDK) folder Ghidra runs on (none = found automatically)"));
        return v;
    }();
    return defs;
}

const PrefDef* findPreference(std::string_view key) {
    for (const auto& d : preferenceDefinitions())
        if (d.key == key) return &d;
    return nullptr;
}

Result<nlohmann::json> PreferenceService::validate(const PrefDef& def, const nlohmann::json& value) {
    switch (def.type) {
        case PrefType::Bool:
            if (!value.is_boolean()) return invalid(def, "expected true or false");
            return value;
        case PrefType::Int: {
            if (!value.is_number_integer()) return invalid(def, "expected a whole number");
            const std::int64_t v = value.get<std::int64_t>();
            if (v == 0 && def.zeroMeansNone) return value;
            if (def.min && v < *def.min) return invalid(def, "minimum is " + std::to_string(*def.min));
            if (def.max && v > *def.max) return invalid(def, "maximum is " + std::to_string(*def.max));
            return value;
        }
        case PrefType::Enum: {
            if (!value.is_string()) return invalid(def, "expected text");
            const std::string s = value.get<std::string>();
            if (std::find(def.allowed.begin(), def.allowed.end(), s) == def.allowed.end()) {
                std::string list;
                for (const auto& a : def.allowed) list += (list.empty() ? "" : ", ") + a;
                return invalid(def, "allowed values are " + list);
            }
            return value;
        }
        case PrefType::NullableString:
            if (value.is_null()) return value;
            [[fallthrough]];
        case PrefType::String: {
            if (!value.is_string()) return invalid(def, "expected text");
            const std::string s = value.get<std::string>();
            if (def.max && static_cast<std::int64_t>(s.size()) > *def.max) return invalid(def, "too long");
            if (std::any_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; }))
                return invalid(def, "control characters are not allowed");
            if (def.type == PrefType::NullableString && s.empty()) return invalid(def, "use none to clear it");
            return value;
        }
    }
    return invalid(def, "unsupported type");
}

Result<std::vector<PrefEntry>> PreferenceService::list() {
    auto g = store_.lock();
    LUDORIS_TRY(st, g.db().prepare("SELECT key, value_json, updated_utc FROM preferences;"));
    std::vector<std::pair<std::string, std::pair<std::string, std::int64_t>>> rows;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        rows.push_back({st.value().text(0), {st.value().text(1), st.value().i64(2)}});
    }
    std::vector<PrefEntry> out;
    for (const auto& def : preferenceDefinitions()) {
        PrefEntry e = defaultEntry(def);
        for (const auto& r : rows) {
            if (r.first != def.key) continue;
            auto j = nlohmann::json::parse(r.second.first, nullptr, false);
            auto ok = j.is_discarded() ? Result<nlohmann::json>(invalid(def, "stored value is damaged")) : validate(def, j);
            if (ok) {   // a stored value that no longer validates falls back to the default
                e.value = ok.value();
                e.isDefault = e.value == e.defaultValue;
                e.updatedUtc = UtcMicros(r.second.second);
            }
        }
        out.push_back(std::move(e));
    }
    return out;
}

Result<PrefEntry> PreferenceService::get(const std::string& key) {
    const PrefDef* def = findPreference(key);
    if (!def) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "'" + key + "' is not a known preference.", key);
    LUDORIS_TRY(all, list());
    for (auto& e : all.value())
        if (e.key == key) return std::move(e);
    return makeError(ErrorCode::Internal, Subsystem::Storage, "Preference lookup failed.", key);
}

Result<PrefEntry> PreferenceService::set(const std::string& key, const nlohmann::json& value) {
    const PrefDef* def = findPreference(key);
    if (!def) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "'" + key + "' is not a known preference.", key);
    LUDORIS_TRY(normalized, validate(*def, value));
    {
        auto g = store_.lock();
        LUDORIS_TRY(st, g.db().prepare("INSERT INTO preferences(key, value_json, updated_utc) VALUES(?,?,?) "
                                       "ON CONFLICT(key) DO UPDATE SET value_json = excluded.value_json, updated_utc = excluded.updated_utc;"));
        st.value().bind(1, key).bind(2, normalized.value().dump()).bind(3, utcNowMicros());
        LUDORIS_CHECK(st.value().run());
    }
    return get(key);
}

Result<PrefEntry> PreferenceService::setFromText(const std::string& key, const std::string& text) {
    const PrefDef* def = findPreference(key);
    if (!def) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "'" + key + "' is not a known preference.", key);
    nlohmann::json v;
    switch (def->type) {
        case PrefType::Bool:
            if (text == "true" || text == "1" || text == "on" || text == "yes") v = true;
            else if (text == "false" || text == "0" || text == "off" || text == "no") v = false;
            else return invalid(*def, "expected true or false");
            break;
        case PrefType::Int: {
            std::int64_t n = 0;
            const auto res = std::from_chars(text.data(), text.data() + text.size(), n);
            if (text.empty() || res.ec != std::errc() || res.ptr != text.data() + text.size()) return invalid(*def, "expected a whole number");
            v = n;
            break;
        }
        case PrefType::NullableString:
            if (text == "none") v = nullptr; else v = text;
            break;
        default:
            v = text;
            break;
    }
    return set(key, v);
}

Status PreferenceService::reset(const std::string& key) {
    if (!findPreference(key)) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "'" + key + "' is not a known preference.", key);
    auto g = store_.lock();
    LUDORIS_TRY(st, g.db().prepare("DELETE FROM preferences WHERE key = ?;"));
    st.value().bind(1, key);
    return st.value().run();
}

}  // namespace ludoris::storage
