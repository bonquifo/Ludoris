#pragma once
// Static inspection results (S1). Observations are clues, never proof of behavior; no field can carry a bottleneck class.
#include "../enum_traits.h"
#include "../measured.h"
#include "../units.h"
#include "../uuid.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris {

enum class EvidenceArea { GraphicsApi, Engine, MemoryApi, FileIoApi, SyncApi, ThreadApi, Upscaler, FrameGeneration, LowLatency,
                          Audio, AntiCheat, Protection, Runtime, FileIdentity, Signing, Container, GameLoop };
LUDORIS_ENUM(EvidenceArea, {EvidenceArea::GraphicsApi, "graphics_api"}, {EvidenceArea::Engine, "engine"},
             {EvidenceArea::MemoryApi, "memory_api"}, {EvidenceArea::FileIoApi, "file_io_api"},
             {EvidenceArea::SyncApi, "sync_api"}, {EvidenceArea::ThreadApi, "thread_api"},
             {EvidenceArea::Upscaler, "upscaler"}, {EvidenceArea::FrameGeneration, "frame_generation"},
             {EvidenceArea::LowLatency, "low_latency"}, {EvidenceArea::Audio, "audio"},
             {EvidenceArea::AntiCheat, "anti_cheat"}, {EvidenceArea::Protection, "protection"},
             {EvidenceArea::Runtime, "runtime"}, {EvidenceArea::FileIdentity, "file_identity"},
             {EvidenceArea::Signing, "signing"}, {EvidenceArea::Container, "container"},
             {EvidenceArea::GameLoop, "game_loop"})

enum class EvidenceStrength { Strong, Weak, None };
LUDORIS_ENUM(EvidenceStrength, {EvidenceStrength::Strong, "strong"}, {EvidenceStrength::Weak, "weak"}, {EvidenceStrength::None, "none"})

enum class InspectionStatus { Running, Completed, Partial, Failed, Canceled, Deferred };
LUDORIS_ENUM(InspectionStatus, {InspectionStatus::Running, "running"}, {InspectionStatus::Completed, "completed"},
             {InspectionStatus::Partial, "partial"}, {InspectionStatus::Failed, "failed"},
             {InspectionStatus::Canceled, "canceled"}, {InspectionStatus::Deferred, "deferred"})

enum class SigningStatus { SignedValid, Unsigned, Invalid, UntrustedRoot, Unknown };
LUDORIS_ENUM(SigningStatus, {SigningStatus::SignedValid, "signed_valid"}, {SigningStatus::Unsigned, "unsigned"},
             {SigningStatus::Invalid, "invalid"}, {SigningStatus::UntrustedRoot, "untrusted_root"},
             {SigningStatus::Unknown, "unknown"})

// One observation with its provenance. `conclusion` is the only thing the observation permits us to say.
struct InspectionEvidence {
    EvidenceId id;
    EvidenceArea area = EvidenceArea::Runtime;
    std::string source;                          // pe_import | pe_delay_import | pe_header | pe_section | file_scan | version_info | authenticode | ghidra | game_code
    std::optional<std::string> moduleName;       // DLL or file name
    std::optional<std::string> fileRelpath;      // relative to the install root (redacted on export)
    std::optional<std::string> peField;          // e.g. "ImportDescriptor[3].Name"; for game_code, how it is reached
    std::optional<std::uint64_t> fileOffset;
    std::optional<std::uint32_t> rva;
    EvidenceStrength strength = EvidenceStrength::Weak;
    std::string observed;                        // the specific observed value
    MetricStatus status = MetricStatus::Ok;
    std::string ruleId;
    std::string ruleVersion;
    std::string conclusion;                      // permitted conclusion text
    std::string explanation;
};

namespace detail {
template <class T>
nlohmann::json optionalJson(const std::optional<T>& v) {
    return v ? nlohmann::json(*v) : nlohmann::json(nullptr);
}
template <class T>
std::optional<T> optionalFrom(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return std::nullopt;
    return it->get<T>();
}
}  // namespace detail

inline void to_json(nlohmann::json& j, const InspectionEvidence& e) {
    j = nlohmann::json{{"id", e.id},
                       {"area", e.area},
                       {"source", e.source},
                       {"moduleName", detail::optionalJson(e.moduleName)},
                       {"fileRelpath", detail::optionalJson(e.fileRelpath)},
                       {"peField", detail::optionalJson(e.peField)},
                       {"fileOffset", detail::optionalJson(e.fileOffset)},
                       {"rva", detail::optionalJson(e.rva)},
                       {"strength", e.strength},
                       {"observed", e.observed},
                       {"status", e.status},
                       {"ruleId", e.ruleId},
                       {"ruleVersion", e.ruleVersion},
                       {"conclusion", e.conclusion},
                       {"explanation", e.explanation}};
}
inline void from_json(const nlohmann::json& j, InspectionEvidence& e) {
    e.id = j.at("id").get<EvidenceId>();
    e.area = j.at("area").get<EvidenceArea>();
    e.source = j.at("source").get<std::string>();
    e.moduleName = detail::optionalFrom<std::string>(j, "moduleName");
    e.fileRelpath = detail::optionalFrom<std::string>(j, "fileRelpath");
    e.peField = detail::optionalFrom<std::string>(j, "peField");
    e.fileOffset = detail::optionalFrom<std::uint64_t>(j, "fileOffset");
    e.rva = detail::optionalFrom<std::uint32_t>(j, "rva");
    e.strength = j.at("strength").get<EvidenceStrength>();
    e.observed = j.at("observed").get<std::string>();
    e.status = j.at("status").get<MetricStatus>();
    e.ruleId = j.at("ruleId").get<std::string>();
    e.ruleVersion = j.at("ruleVersion").get<std::string>();
    e.conclusion = j.at("conclusion").get<std::string>();
    e.explanation = j.at("explanation").get<std::string>();
}

}  // namespace ludoris
