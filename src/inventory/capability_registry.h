#pragma once
#include "../domain/measured.h"
#include "../domain/units.h"

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::inventory {

// One probed capability. Statuses reuse MetricStatus: ok / unsupported / denied / not_collected / lost / invalid.
struct Capability {
    std::string id;
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;       // what the probe found
    std::string remediation;  // what the user can do; empty when the capability is available
    UtcMicros probedAtUtc;
};
void to_json(nlohmann::json& j, const Capability& c);

// Fixed text for each capability id, independent of any probe result.
struct CapabilityText {
    std::string_view id;
    std::string_view title;
    std::string_view meaning;      // what the capability provides, in plain language
    std::string_view remediation;  // supported steps only; never a way around a protection
};
std::span<const CapabilityText> capabilityCatalog();
const CapabilityText* findCapabilityText(std::string_view id);

class CapabilityRegistry {
public:
    void set(Capability c);
    const Capability* find(std::string_view id) const;
    const std::vector<Capability>& all() const { return items_; }
    std::map<std::string, MetricStatus> statuses() const;
    bool empty() const { return items_.empty(); }

private:
    std::vector<Capability> items_;
};

struct CapabilityExplanation {
    std::string id;
    std::string title;
    std::string meaning;
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
    std::string remediation;
    UtcMicros probedAtUtc;
};
void to_json(nlohmann::json& j, const CapabilityExplanation& e);

}  // namespace ludoris::inventory
