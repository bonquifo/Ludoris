#include "app_controller.h"

#include "application/settings.h"

#include "storage/preferences.h"

namespace ludoris::desktop {

AppController::AppController(std::unique_ptr<storage::Store> store)
    : store_(std::move(store)),
      hardware_(std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders())) {
    pool_.setMaxThreadCount(1);
}

AppController::~AppController() {
    stop_.request_stop();
    pool_.waitForDone();
}

std::string AppController::preference(const std::string& key, const std::string& fallback) {
    storage::PreferenceService preferences(*store_);
    const auto entry = preferences.get(key);
    if (!entry || !entry.value().value.is_string()) return fallback;
    return entry.value().value.get<std::string>();
}

void AppController::setPreference(const std::string& key, const std::string& value) {
    storage::PreferenceService preferences(*store_);
    // A preference that cannot be saved only means the choice is not remembered next time.
    (void)preferences.set(key, nlohmann::json(value));
}

int AppController::number(const std::string& key, int fallback) {
    storage::PreferenceService preferences(*store_);
    const auto entry = preferences.get(key);
    if (!entry || !entry.value().value.is_number_integer()) return fallback;
    return entry.value().value.get<int>();
}

void AppController::setNumber(const std::string& key, int value) {
    storage::PreferenceService preferences(*store_);
    (void)preferences.set(key, nlohmann::json(value));
}

bool AppController::flag(const std::string& key) { return application::flag(*store_, key); }

void AppController::setFlag(const std::string& key, bool on) {
    // As with other preferences, a failed write only means the choice is not remembered.
    (void)application::setFlag(*store_, key, on);
}

}  // namespace ludoris::desktop
