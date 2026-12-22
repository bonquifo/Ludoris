#pragma once
// UUID value type and strongly typed IDs. Generation lives in platform (needs the OS random source).
#include <nlohmann/json.hpp>

#include <array>
#include <compare>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ludoris {

struct Uuid {
    std::array<std::uint8_t, 16> bytes{};

    bool isNil() const;
    std::string toString() const;  // lowercase 8-4-4-4-12
    static std::optional<Uuid> parse(std::string_view text);
    // Builds a version-4 (random) UUID from 16 random bytes by setting the version/variant bits.
    static Uuid fromRandomBytes(std::array<std::uint8_t, 16> random);

    auto operator<=>(const Uuid&) const = default;
};

template <class Tag>
struct Id {
    Uuid uuid{};

    bool isNil() const { return uuid.isNil(); }
    std::string toString() const { return uuid.toString(); }
    static std::optional<Id> parse(std::string_view text) {
        auto u = Uuid::parse(text);
        if (!u) return std::nullopt;
        return Id{*u};
    }
    auto operator<=>(const Id&) const = default;
};

template <class Tag>
void to_json(nlohmann::json& j, const Id<Tag>& id) {
    j = id.toString();
}
template <class Tag>
void from_json(const nlohmann::json& j, Id<Tag>& id) {
    const auto s = j.get<std::string>();
    auto p = Id<Tag>::parse(s);
    if (!p) throw std::invalid_argument("invalid id: " + s);
    id = *p;
}

struct GameTag {};
struct BuildTag {};
struct SnapshotTag {};
struct InspectionTag {};
struct EvidenceTag {};
struct SessionTag {};
struct StreamTag {};
struct FindingTag {};
struct ComparisonTag {};
struct EstimateTag {};
struct ArtifactTag {};
struct OperationTag {};

using GameId = Id<GameTag>;
using BuildId = Id<BuildTag>;
using SnapshotId = Id<SnapshotTag>;
using InspectionId = Id<InspectionTag>;
using EvidenceId = Id<EvidenceTag>;
using SessionId = Id<SessionTag>;
using StreamId = Id<StreamTag>;
using FindingId = Id<FindingTag>;
using ComparisonId = Id<ComparisonTag>;
using EstimateId = Id<EstimateTag>;
using ArtifactId = Id<ArtifactTag>;
using OperationId = Id<OperationTag>;

}  // namespace ludoris

template <class Tag>
struct std::hash<ludoris::Id<Tag>> {
    std::size_t operator()(const ludoris::Id<Tag>& id) const noexcept {
        std::size_t h = 1469598103934665603ULL;
        for (auto b : id.uuid.bytes) h = (h ^ b) * 1099511628211ULL;
        return h;
    }
};
