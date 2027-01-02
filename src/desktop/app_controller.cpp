#include "app_controller.h"

#include "application/settings.h"

#include "platform/log.h"
#include "storage/data_root.h"
#include "storage/packed.h"
#include "storage/preferences.h"

namespace ludoris::desktop {

AppController::AppController(std::unique_ptr<storage::Store> store)
    : store_(std::move(store)),
      hardware_(std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders())) {
    pool_.setMaxThreadCount(1);
    for (auto& lane : lanes_) {
        lane.pool.setMaxThreadCount(1);
        auto reader = storage::Store::open(store_->root().root(), storage::OpenMode::ReadOnlyExisting);
        if (reader) lane.reader = std::move(reader.value());
        else logWarn("storage", "a second connection could not be opened: " + reader.error().technicalDetail);
    }
    packer_ = std::jthread([store = store_.get()](std::stop_token stop) {
        const auto done = storage::packed::compact(*store, stop);
        if (!done)
            logWarn("storage", "packing earlier recordings failed: " + done.error().technicalDetail);
        else if (done.value().rowsPacked > 0)
            logInfo("storage", "packed " + std::to_string(done.value().rowsPacked) + " rows of earlier recordings; the store went from " +
                                   std::to_string(done.value().bytesBefore / 1'000'000) + " to " +
                                   std::to_string(done.value().bytesAfter / 1'000'000) + " MB");
    });
}

AppController::~AppController() {
    stop_.request_stop();
    packer_.request_stop();
    packer_ = {};
    pool_.waitForDone();
    for (auto& lane : lanes_) lane.pool.waitForDone();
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
