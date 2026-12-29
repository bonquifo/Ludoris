#pragma once
// GAME_INSIGHT_PLAN WP1/WP2: an optional capture provider that records, as session facts, the display mode under the
// game's window while it runs and the growth of the graphics driver's shader caches. Settings snapshots supplied by the
// caller are recorded once at the start.
#include "../providers.h"
#include "observer_sources.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace ludoris::capture {

struct EnvironmentOptions {
    std::shared_ptr<IDisplaySource> display;             // may be null
    std::shared_ptr<IShaderCacheSource> shaderCache;     // may be null
    // Called once at the start on the observer's thread with the game's program file (empty when unknown); each pair is a
    // (fact kind, value).
    std::function<std::vector<std::pair<std::string, nlohmann::json>>(const std::filesystem::path&)> snapshot;
    int pollMs = 2000;
};

class EnvironmentObserver final : public ICaptureProvider {
public:
    explicit EnvironmentObserver(EnvironmentOptions options) : options_(std::move(options)) {}
    ~EnvironmentObserver() override;

    std::string name() const override { return "environment"; }
    Status start(const ProviderContext& ctx) override;
    ProviderStopReport stop() override;

private:
    void run();
    void fact(const std::string& kind, nlohmann::json value);

    EnvironmentOptions options_;
    ProviderContext ctx_;
    std::thread thread_;
    void* stopEvent_ = nullptr;
    int displayReadings_ = 0;
    int cacheMeasures_ = 0;
};

}  // namespace ludoris::capture
