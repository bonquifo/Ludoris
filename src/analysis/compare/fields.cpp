#include "fields.h"

#include "../../platform/sha256.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace ludoris::analysis {

namespace {

std::string number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// Lower case, single spaces, trimmed: "  High " and "high" are one preset.
std::string canonicalText(const std::string& s) {
    std::string out;
    bool space = false;
    for (const unsigned char ch : s) {
        if (std::isspace(ch)) {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += static_cast<char>(ch < 0x80 ? std::tolower(ch) : ch);
    }
    return out;
}

void put(FieldMap& out, const char* name, std::string value) {
    if (!value.empty()) out[name] = std::move(value);
}

template <class T>
void putEnum(FieldMap& out, const char* name, const Sourced<T>& s, T unknown) {
    if (s.value && *s.value != unknown) put(out, name, std::string(toString(*s.value)));
}

std::string hex4(unsigned v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%04x", v);
    return buf;
}

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

}  // namespace

const std::vector<std::string>& allFields() {
    static const std::vector<std::string> names = {
        field::kBuild,       field::kRoute,       field::kResolution,  field::kRenderScale, field::kQualityPreset,
        field::kUpscaler,    field::kFrameGeneration, field::kRayTracing, field::kFrameCap,  field::kVsync,
        field::kWarmup,      field::kCollector,   field::kGpu,         field::kGpuVram,     field::kFormFactor,
        field::kCpu,         field::kRamCapacity, field::kRamSpeed,    field::kRamModules,  field::kStorageClass,
        field::kStorageLink, field::kGpuDriver,   field::kOsBuild};
    return names;
}

FieldKind fieldKind(const std::string& n) {
    if (n == field::kGpuDriver || n == field::kOsBuild) return FieldKind::Confounder;
    for (const char* h : {field::kGpu, field::kGpuVram, field::kFormFactor, field::kCpu, field::kRamCapacity, field::kRamSpeed,
                          field::kRamModules, field::kStorageClass, field::kStorageLink})
        if (n == h) return FieldKind::Hardware;
    return FieldKind::Condition;
}

bool fieldRequired(const std::string& n) {
    if (fieldKind(n) == FieldKind::Condition) return true;
    for (const char* h : {field::kGpu, field::kGpuVram, field::kCpu, field::kRamCapacity, field::kRamSpeed, field::kStorageClass})
        if (n == h) return true;
    return false;
}

void addConditionFields(FieldMap& out, const TestConditions& c) {
    put(out, field::kRoute, canonicalText(c.routeId));
    if (c.width.value && c.height.value)
        put(out, field::kResolution, std::to_string(*c.width.value) + "x" + std::to_string(*c.height.value));
    if (c.renderScale.value) put(out, field::kRenderScale, number(*c.renderScale.value));
    if (c.qualityPreset.value) put(out, field::kQualityPreset, canonicalText(*c.qualityPreset.value));
    putEnum(out, field::kUpscaler, c.upscaler, UpscalerMode::Unknown);
    putEnum(out, field::kFrameGeneration, c.frameGeneration, OnOffUnknown::Unknown);
    putEnum(out, field::kRayTracing, c.rayTracing, RayTracingMode::Unknown);
    putEnum(out, field::kVsync, c.vsync, OnOffUnknown::Unknown);
    if (c.capMode == CapMode::Uncapped) put(out, field::kFrameCap, "uncapped");
    else if (c.capMode == CapMode::Capped && c.fpsCap.value) put(out, field::kFrameCap, "capped " + std::to_string(*c.fpsCap.value));
    // Warmup and segment are part of the protocol; "none" is a known choice, not a missing value.
    std::string protocol = "warmup " + number(c.warmupSeconds) + " s, segment ";
    protocol += c.selectedSegment ? number(c.selectedSegment->endSeconds - c.selectedSegment->startSeconds) + " s" : "none";
    put(out, field::kWarmup, protocol);
}

void addHardwareFields(FieldMap& out, const HardwareSnapshot& s, const std::string& adapterKey) {
    for (const auto& g : s.gpus) {
        if (g.adapterKey != adapterKey) continue;
        put(out, field::kGpu, hex4(g.vendorId) + ":" + hex4(g.deviceId) + " subsystem " + hex4(g.subsystemId >> 16) + hex4(g.subsystemId & 0xFFFF));
        if (g.dedicatedVramBytes.hasValue())
            put(out, field::kGpuVram, number(std::round(static_cast<double>(*g.dedicatedVramBytes.value) / (kGiB / 4)) / 4) + " GiB");
        if (g.driverVersion.hasValue()) put(out, field::kGpuDriver, *g.driverVersion.value);
    }
    if (!s.cpu.brand.empty())
        put(out, field::kCpu, canonicalText(s.cpu.brand) + " (" + std::to_string(s.cpu.family) + "/" + std::to_string(s.cpu.model) + "/" +
                                  std::to_string(s.cpu.stepping) + ", " + std::to_string(s.cpu.physicalCores) + "c " +
                                  std::to_string(s.cpu.logicalProcessors) + "t)");
    if (s.memory.installedPhysicalBytes.hasValue())
        put(out, field::kRamCapacity, number(std::round(static_cast<double>(*s.memory.installedPhysicalBytes.value) / kGiB)) + " GiB");
    int modules = 0, speed = 0;
    bool speedKnown = true;
    for (const auto& m : s.memory.modules) {
        ++modules;
        if (!m.configuredSpeedMtPerS.hasValue()) speedKnown = false;
        else speed = speed == 0 ? *m.configuredSpeedMtPerS.value : std::min(speed, *m.configuredSpeedMtPerS.value);
    }
    if (modules > 0) {
        put(out, field::kRamModules, std::to_string(modules));
        if (speedKnown) put(out, field::kRamSpeed, std::to_string(speed) + " MT/s");
    }
    // The game's volume is known only when the snapshot mapped exactly that path.
    if (s.storage.size() == 1) {
        const auto& v = s.storage.front();
        const std::string bus = v.busType.hasValue() ? canonicalText(*v.busType.value) : "";
        const std::string media = v.mediaType.hasValue() ? canonicalText(*v.mediaType.value) : "";
        if (bus == "nvme") put(out, field::kStorageClass, "nvme");
        else if (media == "hdd") put(out, field::kStorageClass, "hdd");
        else if (bus == "sata" && media == "ssd") put(out, field::kStorageClass, "sata_ssd");
        else if (!bus.empty() && !media.empty() && media != "unspecified") put(out, field::kStorageClass, bus + "_" + media);
        if (v.linkNegotiated.hasValue()) put(out, field::kStorageLink, *v.linkNegotiated.value);
    }
    if (s.formFactor.hasValue()) put(out, field::kFormFactor, *s.formFactor.value);
    if (!s.osBuild.empty()) put(out, field::kOsBuild, s.osBuild);
}

void addCollectorField(FieldMap& out, SessionKind kind, const nlohmann::json& profile, const nlohmann::json& providers) {
    if (!profile.is_object() || !profile.contains("sampleIntervalMs")) return;
    std::string text = std::string(toString(kind)) + ", sensors every " + std::to_string(profile.value("sampleIntervalMs", 0)) + " ms";
    if (profile.contains("scopes") && profile["scopes"].is_object()) {
        text += profile["scopes"].value("hardwareCounters", true) ? ", counters on" : ", counters off";
        text += profile["scopes"].value("detailedTrace", false) ? ", detailed trace" : "";
        text += profile["scopes"].value("overlay", false) ? ", Ludoris readout on screen" : "";
    }
    if (providers.is_object())
        for (const auto& [name, v] : providers.items())
            if (v.is_object() && v.value("tool", "") == "PresentMon") text += ", PresentMon " + v.value("version", "unknown");
    put(out, field::kCollector, text);
}

std::optional<std::string> buildFingerprint(const std::optional<std::string>& sha) {
    if (!sha || sha->empty()) return std::nullopt;
    const auto h = sha256Hex("ludoris.build:" + *sha);
    if (!h) return std::nullopt;
    return h.value();
}

const char* fieldMatchName(FieldMatch m) {
    switch (m) {
        case FieldMatch::Match: return "match";
        case FieldMatch::Differs: return "differs";
        case FieldMatch::Confounder: return "confounder";
        case FieldMatch::Unknown: break;
    }
    return "unknown";
}

void to_json(nlohmann::json& j, const FieldDiff& d) {
    j = {{"field", d.field},
         {"baseline", d.baseline ? nlohmann::json(*d.baseline) : nlohmann::json(nullptr)},
         {"candidate", d.candidate ? nlohmann::json(*d.candidate) : nlohmann::json(nullptr)},
         {"result", fieldMatchName(d.result)}};
}

std::vector<FieldDiff> compareFields(const FieldMap& a, const FieldMap& b) {
    std::vector<FieldDiff> out;
    for (const auto& name : allFields()) {
        FieldDiff d;
        d.field = name;
        if (const auto it = a.find(name); it != a.end()) d.baseline = it->second;
        if (const auto it = b.find(name); it != b.end()) d.candidate = it->second;
        if (!d.baseline || !d.candidate) d.result = FieldMatch::Unknown;
        else if (*d.baseline == *d.candidate) d.result = FieldMatch::Match;
        else d.result = fieldKind(name) == FieldKind::Confounder ? FieldMatch::Confounder : FieldMatch::Differs;
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<std::string> differingFields(const std::vector<FieldDiff>& matrix) {
    std::vector<std::string> out;
    for (const auto& d : matrix)
        if (d.result == FieldMatch::Differs) out.push_back(d.field);
    return out;
}

std::vector<std::string> unknownRequiredFields(const std::vector<FieldDiff>& matrix) {
    std::vector<std::string> out;
    for (const auto& d : matrix)
        if (d.result == FieldMatch::Unknown && fieldRequired(d.field)) out.push_back(d.field);
    return out;
}

bool sameConfiguration(const std::vector<FieldDiff>& matrix) {
    return differingFields(matrix).empty() && unknownRequiredFields(matrix).empty();
}

}  // namespace ludoris::analysis
