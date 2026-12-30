#include "conditions_fill.h"

#include "nvidia_profile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace ludoris::inspection::settings {

namespace {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<double> number(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end != text.c_str() + text.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<bool> boolean(const std::string& text) {
    const std::string v = lower(text);
    if (v == "true" || v == "on" || v == "yes") return true;
    if (v == "false" || v == "off" || v == "no") return false;
    if (const auto n = number(v)) return *n > 0;
    return std::nullopt;
}

// The files that were read, the player's chosen file first.
std::vector<const GameSettingsFile*> readFiles(const SettingsSnapshot& s) {
    std::vector<const GameSettingsFile*> out;
    for (const auto& f : s.games) {
        if (f.status == MetricStatus::Ok && f.reader == "player") out.push_back(&f);
    }
    for (const auto& f : s.games) {
        if (f.status == MetricStatus::Ok && f.reader != "player") out.push_back(&f);
    }
    return out;
}

const SettingItem* itemWith(const GameSettingsFile& file, SettingMeaning meaning) {
    const auto it = std::ranges::find(file.items, meaning, &SettingItem::meaning);
    return it == file.items.end() ? nullptr : &*it;
}

const SettingItem* firstItem(const std::vector<const GameSettingsFile*>& files, SettingMeaning meaning) {
    for (const auto* file : files) {
        if (const auto* item = itemWith(*file, meaning)) return item;
    }
    return nullptr;
}

const NvidiaSetting* driverSetting(const SettingsSnapshot& s, const char* name) {
    if (!s.nvidia || s.nvidia->status != MetricStatus::Ok) return nullptr;
    const auto it = std::ranges::find(s.nvidia->settings, std::string(name), &NvidiaSetting::name);
    return it == s.nvidia->settings.end() ? nullptr : &*it;
}

template <class T>
void detected(Sourced<T>& field, T value, const char* source) {
    if (field.source != ValueSource::Unknown) return;
    field.value = std::move(value);
    field.source = ValueSource::Detected;
    field.detail = source;
}

// 0 = no limit; absent = the source says nothing usable.
std::optional<int> capValue(double v) {
    if (v <= 0) return 0;
    if (v >= 1 && v <= 1000) return static_cast<int>(std::lround(v));
    return std::nullopt;
}

std::string capText(int cap) { return cap == 0 ? "no limit" : std::to_string(cap) + " fps"; }

void fillCap(TestConditions& c, const SettingsSnapshot& s, const std::vector<const GameSettingsFile*>& files,
             std::vector<SettingsConflict>& conflicts) {
    std::optional<int> game, driver;
    if (const auto* item = firstItem(files, SettingMeaning::FrameCap)) {
        if (const auto v = number(item->value)) game = capValue(*v);
    }
    if (const auto* setting = driverSetting(s, "max_frame_rate")) {
        if (setting->raw <= 1000) driver = static_cast<int>(setting->raw);
    }
    if (game && driver && *driver > 0 && *game != *driver)
        conflicts.push_back({"frame cap", capText(*game), kFromGameSettings, capText(*driver), kFromNvidiaProfile});

    if (c.capMode != CapMode::Unknown) return;
    // Both limiters act, so the lower positive limit is the one in force.
    const bool gameLimits = game && *game > 0;
    const bool driverLimits = driver && *driver > 0;
    if (gameLimits || driverLimits) {
        const bool useDriver = driverLimits && (!gameLimits || *driver < *game);
        c.capMode = CapMode::Capped;
        c.fpsCap = Sourced<int>{};
        detected(c.fpsCap, useDriver ? *driver : *game, useDriver ? kFromNvidiaProfile : kFromGameSettings);
    } else if (game) {
        c.capMode = CapMode::Uncapped;
    }
}

void fillVsync(TestConditions& c, const SettingsSnapshot& s, const std::vector<const GameSettingsFile*>& files,
               std::vector<SettingsConflict>& conflicts) {
    std::optional<bool> game, driver;
    if (const auto* item = firstItem(files, SettingMeaning::VSync)) game = boolean(item->value);
    if (const auto* setting = driverSetting(s, "vertical_sync")) {
        if (setting->text == "off") driver = false;
        else if (setting->text == "fast" || setting->text.starts_with("on")) driver = true;
    }
    const auto text = [](bool on) { return std::string(on ? "on" : "off"); };
    if (game && driver && *game != *driver)
        conflicts.push_back({"VSync", text(*game), kFromGameSettings, text(*driver), kFromNvidiaProfile});
    // A driver override wins over the game's own switch.
    if (driver) detected(c.vsync, *driver ? OnOffUnknown::On : OnOffUnknown::Off, kFromNvidiaProfile);
    else if (game) detected(c.vsync, *game ? OnOffUnknown::On : OnOffUnknown::Off, kFromGameSettings);
}

void fillResolution(TestConditions& c, const std::vector<const GameSettingsFile*>& files) {
    if (c.width.source != ValueSource::Unknown || c.height.source != ValueSource::Unknown) return;
    for (const auto* file : files) {
        const auto* w = itemWith(*file, SettingMeaning::Width);
        const auto* h = itemWith(*file, SettingMeaning::Height);
        if (!w || !h) continue;
        const auto width = number(w->value);
        const auto height = number(h->value);
        if (!width || !height || *width < 1 || *width > 16384 || *height < 1 || *height > 16384) continue;
        detected(c.width, static_cast<int>(*width), kFromGameSettings);
        detected(c.height, static_cast<int>(*height), kFromGameSettings);
        return;
    }
}

void fillRenderScale(TestConditions& c, const std::vector<const GameSettingsFile*>& files) {
    // A game's own render scale says more than Unreal's quality group, which such a game leaves at 100.
    const SettingItem* item = nullptr;
    for (const auto* file : files)
        for (const auto& i : file->items)
            if (!item && i.meaning == SettingMeaning::RenderScale && lower(i.key) != "sg.resolutionquality") item = &i;
    if (!item) item = firstItem(files, SettingMeaning::RenderScale);
    if (!item) return;
    auto v = number(item->value);
    if (!v || *v <= 0) return;   // 0 means "automatic" in Unreal
    if (*v > 4.0) *v /= 100.0;   // written as a percentage
    if (*v >= 0.1 && *v <= 4.0) detected(c.renderScale, *v, kFromGameSettings);
}

// The mode a quality name stands for, for games that keep the technology and its quality apart.
std::optional<UpscalerMode> dlssMode(const std::string& value) {
    if (value.find("dlaa") != std::string::npos) return UpscalerMode::DlssDlaa;
    if (value.find("ultra") != std::string::npos && value.find("perf") != std::string::npos)
        return UpscalerMode::DlssUltraPerformance;
    if (value.find("quality") != std::string::npos)
        return value.find("ultra") != std::string::npos ? UpscalerMode::DlssUltraQuality : UpscalerMode::DlssQuality;
    if (value.find("balance") != std::string::npos) return UpscalerMode::DlssBalanced;
    if (value.find("perf") != std::string::npos) return UpscalerMode::DlssPerformance;
    return std::nullopt;
}

void fillUpscaler(TestConditions& c, const std::vector<const GameSettingsFile*>& files) {
    const auto* item = firstItem(files, SettingMeaning::Upscaler);
    if (!item) return;
    const std::string key = lower(item->key);
    const std::string value = lower(item->value);
    const bool off = value == "off" || value == "none" || value == "native" || value == "0";
    const bool dlss = key.find("dlss") != std::string::npos || value.find("dlss") != std::string::npos;
    std::optional<UpscalerMode> mode;
    if (dlss) {
        mode = dlssMode(value);
        if (!mode)
            if (const auto* quality = firstItem(files, SettingMeaning::UpscalerQuality)) mode = dlssMode(lower(quality->value));
        // Or the game keeps the technology and its quality under two names that both say "upscaling".
        for (const auto* file : files)
            for (const auto& other : file->items)
                if (!mode && other.meaning == SettingMeaning::Upscaler) mode = dlssMode(lower(other.value));
    } else if (key == "fsrmode" || value.find("fsr") != std::string::npos) {
        if (!off) mode = UpscalerMode::Fsr;
    } else if (key == "xessmode" || value.find("xess") != std::string::npos) {
        if (!off) mode = UpscalerMode::Xess;
    } else if (off && value != "0") {
        mode = UpscalerMode::Native;
    }
    if (mode) detected(c.upscaler, *mode, kFromGameSettings);
}

void fillOnOff(Sourced<OnOffUnknown>& field, const std::vector<const GameSettingsFile*>& files, SettingMeaning meaning) {
    const auto* item = firstItem(files, meaning);
    if (!item) return;
    if (const auto v = boolean(item->value)) detected(field, *v ? OnOffUnknown::On : OnOffUnknown::Off, kFromGameSettings);
}

void fillRayTracing(TestConditions& c, const std::vector<const GameSettingsFile*>& files) {
    const auto* item = firstItem(files, SettingMeaning::RayTracing);
    if (!item) return;
    if (const auto v = boolean(item->value))
        detected(c.rayTracing, *v ? RayTracingMode::On : RayTracingMode::Off, kFromGameSettings);
}

void fillQuality(TestConditions& c, const std::vector<const GameSettingsFile*>& files) {
    if (const auto* item = firstItem(files, SettingMeaning::QualityPreset)) {
        const auto n = number(item->value);
        std::string preset = n ? "level " + std::to_string(static_cast<int>(*n)) : item->value;
        detected(c.qualityPreset, std::move(preset), kFromGameSettings);
        return;
    }
    // Unreal's scalability groups: one name when they all agree.
    for (const auto* file : files) {
        std::vector<int> levels;
        for (const auto& item : file->items) {
            if (item.meaning != SettingMeaning::QualityGroup) continue;
            if (const auto n = number(item.value)) levels.push_back(static_cast<int>(*n));
        }
        if (levels.size() < 3) continue;
        static constexpr const char* kNames[] = {"Low", "Medium", "High", "Epic", "Cinematic"};
        const bool same = std::ranges::all_of(levels, [&](int l) { return l == levels.front(); });
        const std::string preset =
            same && levels.front() >= 0 && levels.front() < 5 ? kNames[levels.front()] : "custom";
        detected(c.qualityPreset, preset, kFromGameSettings);
        return;
    }
}

}  // namespace

std::vector<SettingsConflict> fillDetectedConditions(TestConditions& conditions, const SettingsSnapshot& snapshot) {
    std::vector<SettingsConflict> conflicts;
    const auto files = readFiles(snapshot);
    fillCap(conditions, snapshot, files, conflicts);
    fillVsync(conditions, snapshot, files, conflicts);
    fillResolution(conditions, files);
    fillRenderScale(conditions, files);
    fillUpscaler(conditions, files);
    fillOnOff(conditions.frameGeneration, files, SettingMeaning::FrameGeneration);
    fillRayTracing(conditions, files);
    fillQuality(conditions, files);
    return conflicts;
}

}  // namespace ludoris::inspection::settings
