#pragma once
// B5.1: what makes two runs comparable. Every run is reduced to a flat map of canonical text values (test conditions,
// collector configuration, hardware identity, driver and OS). Matching is a field-by-field comparison of two maps; a
// field nobody recorded is absent, and absence never counts as a match.
#include "../../domain/conditions.h"
#include "../../domain/dto/capture.h"
#include "../../domain/dto/hardware.h"

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

using FieldMap = std::map<std::string, std::string>;   // field name -> canonical value; unknown fields are absent

namespace field {
// Test conditions and protocol (the core required match).
inline constexpr const char* kBuild = "build";
inline constexpr const char* kRoute = "route";
inline constexpr const char* kResolution = "resolution";
inline constexpr const char* kRenderScale = "render_scale";
inline constexpr const char* kQualityPreset = "quality_preset";
inline constexpr const char* kUpscaler = "upscaler";
inline constexpr const char* kFrameGeneration = "frame_generation";
inline constexpr const char* kRayTracing = "ray_tracing";
inline constexpr const char* kFrameCap = "frame_cap";
inline constexpr const char* kVsync = "vsync";
inline constexpr const char* kWarmup = "warmup_protocol";
inline constexpr const char* kCollector = "collector";
// Hardware identity.
inline constexpr const char* kGpu = "gpu";
inline constexpr const char* kGpuVram = "gpu_vram";
inline constexpr const char* kFormFactor = "form_factor";
inline constexpr const char* kCpu = "cpu";
inline constexpr const char* kRamCapacity = "ram_capacity";
inline constexpr const char* kRamSpeed = "ram_speed";
inline constexpr const char* kRamModules = "ram_modules";
inline constexpr const char* kStorageClass = "storage_class";
inline constexpr const char* kStorageLink = "storage_link";
// Confounders: reported, never disqualifying.
inline constexpr const char* kGpuDriver = "gpu_driver";
inline constexpr const char* kOsBuild = "os_build";
}  // namespace field

enum class FieldKind { Condition, Hardware, Confounder };
FieldKind fieldKind(const std::string& name);
// A required field must be known on both sides before two runs count as the same configuration.
bool fieldRequired(const std::string& name);
const std::vector<std::string>& allFields();

// Fields taken from the test conditions. Player-entered values are asserted, not measured.
void addConditionFields(FieldMap& out, const TestConditions& c);
// Hardware of the adapter `adapterKey` in a stored snapshot.
void addHardwareFields(FieldMap& out, const HardwareSnapshot& s, const std::string& adapterKey);
void addCollectorField(FieldMap& out, SessionKind kind, const nlohmann::json& captureProfile, const nlohmann::json& providerVersions);
// The build is identified by a fingerprint of the executable's hash, so exports never carry the hash itself.
std::optional<std::string> buildFingerprint(const std::optional<std::string>& executableSha256);

enum class FieldMatch { Match, Differs, Unknown, Confounder };
const char* fieldMatchName(FieldMatch m);

struct FieldDiff {
    std::string field;
    std::optional<std::string> baseline, candidate;
    FieldMatch result = FieldMatch::Unknown;
};
void to_json(nlohmann::json& j, const FieldDiff& d);

// One entry per field in allFields() order.
std::vector<FieldDiff> compareFields(const FieldMap& baseline, const FieldMap& candidate);
std::vector<std::string> differingFields(const std::vector<FieldDiff>& matrix);       // Differs only
std::vector<std::string> unknownRequiredFields(const std::vector<FieldDiff>& matrix);
// Same configuration: nothing differs (confounders aside) and every required field is known on both sides.
bool sameConfiguration(const std::vector<FieldDiff>& matrix);

}  // namespace ludoris::analysis
