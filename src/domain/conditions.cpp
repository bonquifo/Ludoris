#include "conditions.h"

#include <cmath>

namespace ludoris {

std::string upscalerName(UpscalerMode mode) {
    switch (mode) {
        case UpscalerMode::Native: return "Native";
        case UpscalerMode::DlssUltraQuality: return "DLSS Ultra Quality";
        case UpscalerMode::DlssQuality: return "DLSS Quality";
        case UpscalerMode::DlssBalanced: return "DLSS Balanced";
        case UpscalerMode::DlssPerformance: return "DLSS Performance";
        case UpscalerMode::DlssUltraPerformance: return "DLSS Ultra Performance";
        case UpscalerMode::DlssDlaa: return "DLAA";
        case UpscalerMode::Fsr: return "FSR";
        case UpscalerMode::Xess: return "XeSS";
        case UpscalerMode::Other: return "Other upscaler";
        case UpscalerMode::Unknown: break;
    }
    return {};
}

void to_json(nlohmann::json& j, const TimeSegment& s) {
    j = nlohmann::json{{"start_s", s.startSeconds}, {"end_s", s.endSeconds}};
}
void from_json(const nlohmann::json& j, TimeSegment& s) {
    s.startSeconds = j.at("start_s").get<double>();
    s.endSeconds = j.at("end_s").get<double>();
}

void to_json(nlohmann::json& j, const TestConditions& c) {
    j = nlohmann::json{{"schema", kConditionsSchema},
                       {"route_id", c.routeId},
                       {"route_notes", c.routeNotes},
                       {"width", c.width},
                       {"height", c.height},
                       {"quality_preset", c.qualityPreset},
                       {"render_scale", c.renderScale},
                       {"upscaler", c.upscaler},
                       {"frame_generation", c.frameGeneration},
                       {"ray_tracing", c.rayTracing},
                       {"cap_mode", c.capMode},
                       {"fps_cap", c.fpsCap},
                       {"vsync", c.vsync},
                       {"display_refresh_hz", c.displayRefreshHz},
                       {"warmup_s", c.warmupSeconds},
                       {"selected_segment", c.selectedSegment ? nlohmann::json(*c.selectedSegment) : nlohmann::json(nullptr)},
                       {"target_fps", c.targetFps ? nlohmann::json(*c.targetFps) : nlohmann::json(nullptr)}};
}

void from_json(const nlohmann::json& j, TestConditions& c) {
    c = TestConditions{};
    if (j.contains("schema")) {
        const auto schema = j.at("schema").get<std::string>();
        if (schema != kConditionsSchema && schema != kConditionsSchema1_0)
            throw std::invalid_argument("unsupported conditions schema: " + schema);
    }
    c.routeId = j.value("route_id", "");
    c.routeNotes = j.value("route_notes", "");
    auto get = [&](const char* key, auto& field) {
        if (j.contains(key)) field = j.at(key).get<std::remove_reference_t<decltype(field)>>();
    };
    get("width", c.width);
    get("height", c.height);
    get("quality_preset", c.qualityPreset);
    get("render_scale", c.renderScale);
    get("upscaler", c.upscaler);
    get("frame_generation", c.frameGeneration);
    get("ray_tracing", c.rayTracing);
    get("cap_mode", c.capMode);
    get("fps_cap", c.fpsCap);
    get("vsync", c.vsync);
    get("display_refresh_hz", c.displayRefreshHz);
    c.warmupSeconds = j.value("warmup_s", 0.0);
    if (j.contains("selected_segment") && !j.at("selected_segment").is_null())
        c.selectedSegment = j.at("selected_segment").get<TimeSegment>();
    if (j.contains("target_fps") && !j.at("target_fps").is_null()) c.targetFps = j.at("target_fps").get<double>();
}

namespace {
template <class T>
void checkSourcing(const char* name, const Sourced<T>& s, std::vector<std::string>& issues) {
    if (s.source == ValueSource::Unknown && s.value.has_value())
        issues.push_back(std::string(name) + ": a value is set but its source is 'unknown'");
    if (s.source != ValueSource::Unknown && !s.value.has_value())
        issues.push_back(std::string(name) + ": source is '" + std::string(toString(s.source)) + "' but no value is set");
}
bool finitePositive(double v) { return std::isfinite(v) && v > 0.0; }
}  // namespace

void fillUnknown(TestConditions& into, const TestConditions& detected) {
    const auto fill = [](auto& field, const auto& from) {
        if (field.source == ValueSource::Unknown && from.source != ValueSource::Unknown) field = from;
    };
    fill(into.width, detected.width);
    fill(into.height, detected.height);
    fill(into.qualityPreset, detected.qualityPreset);
    fill(into.renderScale, detected.renderScale);
    fill(into.upscaler, detected.upscaler);
    fill(into.frameGeneration, detected.frameGeneration);
    fill(into.rayTracing, detected.rayTracing);
    fill(into.vsync, detected.vsync);
    fill(into.displayRefreshHz, detected.displayRefreshHz);
    if (into.capMode == CapMode::Unknown) {
        into.capMode = detected.capMode;
        into.fpsCap = detected.fpsCap;
    }
}

std::vector<std::string> conditionsIssues(const TestConditions& c) {
    std::vector<std::string> issues;
    if (c.routeId.size() > 256) issues.push_back("route_id: longer than 256 characters");
    if (c.routeNotes.size() > 4096) issues.push_back("route_notes: longer than 4096 characters");

    checkSourcing("width", c.width, issues);
    checkSourcing("height", c.height, issues);
    checkSourcing("quality_preset", c.qualityPreset, issues);
    checkSourcing("render_scale", c.renderScale, issues);
    checkSourcing("upscaler", c.upscaler, issues);
    checkSourcing("frame_generation", c.frameGeneration, issues);
    checkSourcing("ray_tracing", c.rayTracing, issues);
    checkSourcing("fps_cap", c.fpsCap, issues);
    checkSourcing("vsync", c.vsync, issues);
    checkSourcing("display_refresh_hz", c.displayRefreshHz, issues);

    if (c.width.value.has_value() != c.height.value.has_value())
        issues.push_back("resolution: width and height must be provided together");
    if (c.width.value && (*c.width.value < 1 || *c.width.value > 16384)) issues.push_back("width: must be 1..16384");
    if (c.height.value && (*c.height.value < 1 || *c.height.value > 16384)) issues.push_back("height: must be 1..16384");
    if (c.qualityPreset.value && (c.qualityPreset.value->empty() || c.qualityPreset.value->size() > 64))
        issues.push_back("quality_preset: must be 1..64 characters");
    if (c.renderScale.value && (!std::isfinite(*c.renderScale.value) || *c.renderScale.value < 0.1 || *c.renderScale.value > 4.0))
        issues.push_back("render_scale: must be 0.1..4.0");

    if (c.capMode == CapMode::Capped) {
        if (!c.fpsCap.value) issues.push_back("fps_cap: required when cap_mode is 'capped'");
        else if (*c.fpsCap.value < 1 || *c.fpsCap.value > 1000) issues.push_back("fps_cap: must be 1..1000");
    } else if (c.fpsCap.value) {
        issues.push_back("fps_cap: must be empty unless cap_mode is 'capped'");
    }
    if (c.displayRefreshHz.value && (!finitePositive(*c.displayRefreshHz.value) || *c.displayRefreshHz.value > 1000))
        issues.push_back("display_refresh_hz: must be 0..1000 (exclusive of 0)");

    if (!std::isfinite(c.warmupSeconds) || c.warmupSeconds < 0 || c.warmupSeconds > 3600)
        issues.push_back("warmup_s: must be 0..3600");
    if (c.selectedSegment) {
        const auto& s = *c.selectedSegment;
        if (!std::isfinite(s.startSeconds) || !std::isfinite(s.endSeconds) || s.startSeconds < 0 || s.endSeconds <= s.startSeconds ||
            s.endSeconds > 1.0e6)
            issues.push_back("selected_segment: requires 0 <= start < end <= 1000000");
    }
    if (c.targetFps && (!finitePositive(*c.targetFps) || *c.targetFps > 1000)) issues.push_back("target_fps: must be > 0 and <= 1000");
    return issues;
}

Status validateConditions(const TestConditions& c) {
    const auto issues = conditionsIssues(c);
    if (issues.empty()) return Ok();
    std::string detail;
    for (const auto& i : issues) {
        if (!detail.empty()) detail += "; ";
        detail += i;
    }
    return makeError(ErrorCode::ValidationFailed, Subsystem::Domain, "The test conditions are not valid.", detail);
}

}  // namespace ludoris
