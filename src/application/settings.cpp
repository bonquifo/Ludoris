#include "settings.h"

#include "../storage/preferences.h"

namespace ludoris::application {

bool flag(storage::Store& store, const std::string& key) {
    storage::PreferenceService preferences(store);
    const auto entry = preferences.get(key);
    return entry && entry.value().value.is_boolean() && entry.value().value.get<bool>();
}

Status setFlag(storage::Store& store, const std::string& key, bool on) {
    storage::PreferenceService preferences(store);
    LUDORIS_CHECK(preferences.set(key, nlohmann::json(on)));
    return Ok();
}

}  // namespace ludoris::application
