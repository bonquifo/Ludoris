#include "settings_snapshot.h"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace ludoris::inspection::settings {

namespace {

template <class T>
nlohmann::json optionalJson(const std::optional<T>& v) {
    return v ? nlohmann::json(*v) : nlohmann::json(nullptr);
}
template <class T>
std::optional<T> optionalFrom(const nlohmann::json& j, const char* key) {
    if (!j.contains(key) || j.at(key).is_null()) return std::nullopt;
    return j.at(key).get<T>();
}

std::string onOff(const std::optional<bool>& v) { return !v ? "" : *v ? "on" : "off"; }

std::map<std::string, std::string> windowsValues(const WindowsSettings& w) {
    return {{"hardware_scheduling", onOff(w.hardwareScheduling)},
            {"game_mode", w.gameMode},
            {"windowed_optimizations", onOff(w.windowedOptimizations)},
            {"variable_refresh_optimization", onOff(w.variableRefreshOptimization)},
            {"gpu_preference", w.gpuPreference},
            {"power_plan", w.powerPlan}};
}

std::map<std::string, std::string> nvidiaValues(const NvidiaProfile& p) {
    std::map<std::string, std::string> out;
    for (const auto& s : p.settings) out[s.name] = s.text;
    return out;
}

void compare(const std::string& source, const std::map<std::string, std::string>& a,
             const std::map<std::string, std::string>& b, std::vector<SettingChange>& out) {
    std::map<std::string, std::pair<std::string, std::string>> merged;
    for (const auto& [k, v] : a) merged[k].first = v;
    for (const auto& [k, v] : b) merged[k].second = v;
    for (const auto& [k, v] : merged) {
        if (v.first != v.second) out.push_back({source, k, v.first, v.second});
    }
}

std::map<std::string, std::string> gameValues(const SettingsSnapshot& s) {
    std::map<std::string, std::string> out;
    for (const auto& file : s.games) {
        if (file.status != MetricStatus::Ok) continue;
        for (const auto& item : file.items) out[file.fileName + ": " + item.key] = item.value;
    }
    return out;
}

bool readAnyFile(const SettingsSnapshot& s) {
    return std::ranges::any_of(s.games, [](const GameSettingsFile& f) { return f.status == MetricStatus::Ok; });
}

}  // namespace

void to_json(nlohmann::json& j, const SettingItem& v) {
    j = nlohmann::json{{"key", v.key}, {"value", v.value}, {"meaning", v.meaning}};
}
void from_json(const nlohmann::json& j, SettingItem& v) {
    v.key = j.at("key").get<std::string>();
    v.value = j.at("value").get<std::string>();
    v.meaning = j.at("meaning").get<SettingMeaning>();
}

void to_json(nlohmann::json& j, const GameSettingsFile& v) {
    j = nlohmann::json{{"reader", v.reader},     {"file_name", v.fileName}, {"location", v.location},
                       {"modified_utc_us", optionalJson(v.modifiedUtcMicros)}, {"sha256", v.sha256},
                       {"items", v.items},       {"status", v.status},       {"reason", v.reason}};
}
void from_json(const nlohmann::json& j, GameSettingsFile& v) {
    v = GameSettingsFile{};
    v.reader = j.at("reader").get<std::string>();
    v.fileName = j.at("file_name").get<std::string>();
    v.location = j.at("location").get<SettingsLocation>();
    v.modifiedUtcMicros = optionalFrom<std::int64_t>(j, "modified_utc_us");
    v.sha256 = j.value("sha256", "");
    v.items = j.at("items").get<std::vector<SettingItem>>();
    v.status = j.at("status").get<MetricStatus>();
    v.reason = j.value("reason", "");
}

void to_json(nlohmann::json& j, const WindowsSettings& v) {
    j = nlohmann::json{{"hardware_scheduling", optionalJson(v.hardwareScheduling)},
                       {"game_mode", v.gameMode},
                       {"windowed_optimizations", optionalJson(v.windowedOptimizations)},
                       {"variable_refresh_optimization", optionalJson(v.variableRefreshOptimization)},
                       {"gpu_preference", v.gpuPreference},
                       {"power_plan", v.powerPlan}};
}
void from_json(const nlohmann::json& j, WindowsSettings& v) {
    v = WindowsSettings{};
    v.hardwareScheduling = optionalFrom<bool>(j, "hardware_scheduling");
    v.gameMode = j.value("game_mode", "");
    v.windowedOptimizations = optionalFrom<bool>(j, "windowed_optimizations");
    v.variableRefreshOptimization = optionalFrom<bool>(j, "variable_refresh_optimization");
    v.gpuPreference = j.value("gpu_preference", "");
    v.powerPlan = j.value("power_plan", "");
}

void to_json(nlohmann::json& j, const NvidiaSetting& v) {
    j = nlohmann::json{{"name", v.name}, {"raw", v.raw}, {"text", v.text}, {"from_application", v.fromApplication}};
}
void from_json(const nlohmann::json& j, NvidiaSetting& v) {
    v.name = j.at("name").get<std::string>();
    v.raw = j.at("raw").get<std::uint32_t>();
    v.text = j.at("text").get<std::string>();
    v.fromApplication = j.value("from_application", false);
}

void to_json(nlohmann::json& j, const NvidiaProfile& v) {
    j = nlohmann::json{{"status", v.status}, {"reason", v.reason}, {"application_profile", v.applicationProfile},
                       {"settings", v.settings}};
}
void from_json(const nlohmann::json& j, NvidiaProfile& v) {
    v = NvidiaProfile{};
    v.status = j.at("status").get<MetricStatus>();
    v.reason = j.value("reason", "");
    v.applicationProfile = j.value("application_profile", false);
    v.settings = j.at("settings").get<std::vector<NvidiaSetting>>();
}

void to_json(nlohmann::json& j, const SettingsSnapshot& v) {
    j = nlohmann::json{{"schema", kSnapshotSchema},
                       {"taken_utc_us", v.takenUtcMicros},
                       {"games", v.games},
                       {"windows", optionalJson(v.windows)},
                       {"nvidia", optionalJson(v.nvidia)}};
}
void from_json(const nlohmann::json& j, SettingsSnapshot& v) {
    if (j.at("schema").get<std::string>() != kSnapshotSchema)
        throw std::invalid_argument("unsupported settings snapshot schema");
    v = SettingsSnapshot{};
    v.takenUtcMicros = j.value("taken_utc_us", std::int64_t{0});
    v.games = j.at("games").get<std::vector<GameSettingsFile>>();
    v.windows = optionalFrom<WindowsSettings>(j, "windows");
    v.nvidia = optionalFrom<NvidiaProfile>(j, "nvidia");
}

std::vector<SettingChange> settingsChanges(const SettingsSnapshot& before, const SettingsSnapshot& after) {
    std::vector<SettingChange> out;
    if (readAnyFile(before) && readAnyFile(after)) compare("game settings", gameValues(before), gameValues(after), out);
    if (before.windows && after.windows)
        compare("Windows", windowsValues(*before.windows), windowsValues(*after.windows), out);
    if (before.nvidia && after.nvidia && before.nvidia->status == MetricStatus::Ok &&
        after.nvidia->status == MetricStatus::Ok)
        compare("NVIDIA profile", nvidiaValues(*before.nvidia), nvidiaValues(*after.nvidia), out);
    return out;
}

}  // namespace ludoris::inspection::settings
