#pragma once
// Typed, validated user preferences (DB1). Unknown keys and out-of-range values are rejected, never stored.
#include "../domain/units.h"
#include "store.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::storage {

enum class PrefType { Bool, Int, String, Enum, NullableString };

struct PrefDef {
    std::string key;
    std::string group;
    PrefType type = PrefType::String;
    nlohmann::json defaultValue;
    std::optional<std::int64_t> min;
    std::optional<std::int64_t> max;          // Int range, or String max length
    std::vector<std::string> allowed;         // Enum values
    bool zeroMeansNone = false;               // Int: 0 is also allowed, below min, and means "no limit"
    std::string description;
};

const std::vector<PrefDef>& preferenceDefinitions();
const PrefDef* findPreference(std::string_view key);

struct PrefEntry {
    std::string key;
    std::string group;
    nlohmann::json value;
    nlohmann::json defaultValue;
    bool isDefault = true;
    std::optional<UtcMicros> updatedUtc;
    std::string description;
    nlohmann::json constraints;               // {"type":..., "min":..., "max":..., "allowed":[...]}
};

class PreferenceService {
public:
    explicit PreferenceService(Store& store) : store_(store) {}

    Result<std::vector<PrefEntry>> list();
    Result<PrefEntry> get(const std::string& key);
    Result<PrefEntry> set(const std::string& key, const nlohmann::json& value);
    // Parses CLI text for the key's type ("true", "1800", "grid", "none" for a nullable value) and calls set().
    Result<PrefEntry> setFromText(const std::string& key, const std::string& text);
    Status reset(const std::string& key);

    // Validation only (no storage); returns the normalized value.
    static Result<nlohmann::json> validate(const PrefDef& def, const nlohmann::json& value);

private:
    Store& store_;
};

}  // namespace ludoris::storage
