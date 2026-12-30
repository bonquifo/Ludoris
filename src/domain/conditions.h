#pragma once
// TestConditions: what the player was doing and with which settings. Each field records where its value came from.
#include "enum_traits.h"
#include "result.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris {

enum class ValueSource { Manual, Detected, Unknown };
LUDORIS_ENUM(ValueSource, {ValueSource::Manual, "manual"}, {ValueSource::Detected, "detected"},
             {ValueSource::Unknown, "unknown"})

enum class UpscalerMode { Native, DlssUltraQuality, DlssQuality, DlssBalanced, DlssPerformance, DlssUltraPerformance, DlssDlaa,
                          Fsr, Xess, Other, Unknown };
LUDORIS_ENUM(UpscalerMode, {UpscalerMode::Native, "native"}, {UpscalerMode::DlssUltraQuality, "dlss_ultra_quality"},
             {UpscalerMode::DlssQuality, "dlss_quality"},
             {UpscalerMode::DlssBalanced, "dlss_balanced"}, {UpscalerMode::DlssPerformance, "dlss_performance"},
             {UpscalerMode::DlssUltraPerformance, "dlss_ultra_performance"}, {UpscalerMode::DlssDlaa, "dlss_dlaa"},
             {UpscalerMode::Fsr, "fsr"}, {UpscalerMode::Xess, "xess"}, {UpscalerMode::Other, "other"},
             {UpscalerMode::Unknown, "unknown"})

// The mode as it is shown to the player; empty for Unknown.
std::string upscalerName(UpscalerMode mode);

enum class OnOffUnknown { Off, On, Unknown };
LUDORIS_ENUM(OnOffUnknown, {OnOffUnknown::Off, "off"}, {OnOffUnknown::On, "on"}, {OnOffUnknown::Unknown, "unknown"})

enum class RayTracingMode { Off, On, PathTracing, Unknown };
LUDORIS_ENUM(RayTracingMode, {RayTracingMode::Off, "off"}, {RayTracingMode::On, "on"},
             {RayTracingMode::PathTracing, "path_tracing"}, {RayTracingMode::Unknown, "unknown"})

enum class CapMode { Unknown, Uncapped, Capped };
LUDORIS_ENUM(CapMode, {CapMode::Unknown, "unknown"}, {CapMode::Uncapped, "uncapped"}, {CapMode::Capped, "capped"})

template <class T>
struct Sourced {
    std::optional<T> value;
    ValueSource source = ValueSource::Unknown;
    std::string detail{};  // where a detected value came from, e.g. "game settings file"; empty for manual values
};
template <class T>
void to_json(nlohmann::json& j, const Sourced<T>& s) {
    j = nlohmann::json{{"value", s.value.has_value() ? nlohmann::json(*s.value) : nlohmann::json(nullptr)},
                       {"source", s.source}};
    if (!s.detail.empty()) j["detail"] = s.detail;
}
template <class T>
void from_json(const nlohmann::json& j, Sourced<T>& s) {
    s = Sourced<T>{};
    s.source = j.value("source", ValueSource::Unknown);
    s.detail = j.value("detail", std::string());
    if (j.contains("value") && !j.at("value").is_null()) s.value = j.at("value").get<T>();
}

struct TimeSegment {
    double startSeconds = 0;
    double endSeconds = 0;
};
void to_json(nlohmann::json& j, const TimeSegment& s);
void from_json(const nlohmann::json& j, TimeSegment& s);

struct TestConditions {
    std::string routeId;     // scenario/route identifier chosen by the player (matching key)
    std::string routeNotes;
    Sourced<int> width;
    Sourced<int> height;
    Sourced<std::string> qualityPreset;
    Sourced<double> renderScale;  // 1.0 = native
    Sourced<UpscalerMode> upscaler;
    Sourced<OnOffUnknown> frameGeneration;
    Sourced<RayTracingMode> rayTracing;
    CapMode capMode = CapMode::Unknown;  // Unknown / Uncapped / Capped
    Sourced<int> fpsCap;                 // only meaningful when capMode == Capped
    Sourced<OnOffUnknown> vsync;
    Sourced<double> displayRefreshHz;
    double warmupSeconds = 0;
    std::optional<TimeSegment> selectedSegment;  // player-selected analysis window within the session
    std::optional<double> targetFps;              // a goal, never an assumed cap
};
void to_json(nlohmann::json& j, const TestConditions& c);
void from_json(const nlohmann::json& j, TestConditions& c);

// Takes from `detected` every setting `into` does not have yet. Values already there are never changed.
void fillUnknown(TestConditions& into, const TestConditions& detected);

// Human-readable list of problems; empty when valid.
std::vector<std::string> conditionsIssues(const TestConditions& c);
Status validateConditions(const TestConditions& c);

// 1.1 adds Sourced<T>::detail. 1.0 documents still load.
inline constexpr const char* kConditionsSchema = "ludoris.conditions/1.1";
inline constexpr const char* kConditionsSchema1_0 = "ludoris.conditions/1.0";

}  // namespace ludoris
