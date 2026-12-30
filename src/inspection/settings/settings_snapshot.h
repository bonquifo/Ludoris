#pragma once
// What a game's settings file, Windows and the NVIDIA driver profile say about one game. Read-only: only recognized
// keys and their values are kept, never a file or its path. Schema ludoris.settings_snapshot/1.0.
#include "../../domain/enum_traits.h"
#include "../../domain/measured.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris {

// What a recognized key means. The key dictionary is in settings_parse.cpp.
enum class SettingMeaning { FrameCap, BackgroundCap, VSync, RefreshRate, WindowMode, Width, Height, RenderScale,
                            Upscaler, FrameGeneration, RayTracing, QualityPreset, QualityGroup, DynamicResolution, UpscalerQuality,
                            EngineOption };
LUDORIS_ENUM(SettingMeaning, {SettingMeaning::FrameCap, "frame_cap"}, {SettingMeaning::BackgroundCap, "background_cap"},
             {SettingMeaning::VSync, "vsync"}, {SettingMeaning::RefreshRate, "refresh_rate"},
             {SettingMeaning::WindowMode, "window_mode"}, {SettingMeaning::Width, "width"},
             {SettingMeaning::Height, "height"}, {SettingMeaning::RenderScale, "render_scale"},
             {SettingMeaning::Upscaler, "upscaler"}, {SettingMeaning::FrameGeneration, "frame_generation"},
             {SettingMeaning::RayTracing, "ray_tracing"}, {SettingMeaning::QualityPreset, "quality_preset"},
             {SettingMeaning::QualityGroup, "quality_group"},
             {SettingMeaning::DynamicResolution, "dynamic_resolution"},
             {SettingMeaning::UpscalerQuality, "upscaler_quality"}, {SettingMeaning::EngineOption, "engine_option"})

enum class SettingsLocation { LocalAppData, Registry, Documents, SavedGames, PlayerChosen, RoamingAppData, LocalAppDataLow };
LUDORIS_ENUM(SettingsLocation, {SettingsLocation::LocalAppData, "local_app_data"},
             {SettingsLocation::Registry, "registry"}, {SettingsLocation::Documents, "documents"},
             {SettingsLocation::SavedGames, "saved_games"}, {SettingsLocation::PlayerChosen, "player_chosen"},
             {SettingsLocation::RoamingAppData, "roaming_app_data"}, {SettingsLocation::LocalAppDataLow, "local_app_data_low"})

}  // namespace ludoris

namespace ludoris::inspection::settings {

inline constexpr const char* kSnapshotSchema = "ludoris.settings_snapshot/1.0";
inline constexpr std::size_t kMaxValueChars = 64;

struct SettingItem {
    std::string key;     // as written in the file, cut at 64 characters
    std::string value;   // as written, cut at 64 characters; a limit switched off by its own "_enabled" key reads "0"
    SettingMeaning meaning = SettingMeaning::QualityPreset;
    bool operator==(const SettingItem&) const = default;
};

// One settings file (or a Unity game's PlayerPrefs) that was found. status != Ok means it was found but not read.
struct GameSettingsFile {
    std::string reader;                               // "unreal", "unity", "table", "found", "player"
    std::string fileName;                             // the name only; "PlayerPrefs" for the registry
    SettingsLocation location = SettingsLocation::PlayerChosen;
    std::optional<std::int64_t> modifiedUtcMicros;    // absent for the registry
    std::string sha256;                               // of the file bytes; of the recognized items for the registry
    std::vector<SettingItem> items;
    MetricStatus status = MetricStatus::Ok;
    std::string reason;                               // why status is not Ok
    bool operator==(const GameSettingsFile&) const = default;
};

struct WindowsSettings {
    std::optional<bool> hardwareScheduling;           // hardware-accelerated GPU scheduling; absent = not set
    std::string gameMode;                             // "on", "off", "default", "" = unknown
    std::optional<bool> windowedOptimizations;        // "Optimizations for windowed games", this program or global
    std::optional<bool> variableRefreshOptimization;  // Windows' own variable refresh switch
    std::string gpuPreference;                        // "default", "power_saving", "high_performance"
    std::string powerPlan;                            // "balanced", "high_performance", "ultimate", "power_saver",
                                                      // "other", "" = unknown
    bool operator==(const WindowsSettings&) const = default;
};

struct NvidiaSetting {
    std::string name;             // "max_frame_rate", "vertical_sync", ...
    std::uint32_t raw = 0;        // the driver's value
    std::string text;             // readable form
    bool fromApplication = false; // false: the global profile
    bool operator==(const NvidiaSetting&) const = default;
};

struct NvidiaProfile {
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
    bool applicationProfile = false;   // the driver has a profile for this program
    std::vector<NvidiaSetting> settings;
    bool operator==(const NvidiaProfile&) const = default;
};

struct SettingsSnapshot {
    std::int64_t takenUtcMicros = 0;
    std::vector<GameSettingsFile> games;
    std::optional<WindowsSettings> windows;
    std::optional<NvidiaProfile> nvidia;
};

void to_json(nlohmann::json& j, const SettingItem& v);
void from_json(const nlohmann::json& j, SettingItem& v);
void to_json(nlohmann::json& j, const GameSettingsFile& v);
void from_json(const nlohmann::json& j, GameSettingsFile& v);
void to_json(nlohmann::json& j, const WindowsSettings& v);
void from_json(const nlohmann::json& j, WindowsSettings& v);
void to_json(nlohmann::json& j, const NvidiaSetting& v);
void from_json(const nlohmann::json& j, NvidiaSetting& v);
void to_json(nlohmann::json& j, const NvidiaProfile& v);
void from_json(const nlohmann::json& j, NvidiaProfile& v);
void to_json(nlohmann::json& j, const SettingsSnapshot& v);
void from_json(const nlohmann::json& j, SettingsSnapshot& v);   // throws on an unknown schema

// One setting that differs between two recordings. An empty value means "not there".
struct SettingChange {
    std::string source;   // "game settings", "Windows", "NVIDIA profile"
    std::string key;
    std::string before;
    std::string after;
    bool operator==(const SettingChange&) const = default;
};
// Compares only sources both snapshots could read, so a missing file is not listed as every setting changing.
std::vector<SettingChange> settingsChanges(const SettingsSnapshot& before, const SettingsSnapshot& after);

}  // namespace ludoris::inspection::settings
