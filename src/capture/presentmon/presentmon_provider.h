#pragma once
// B3.4/B3.8: PresentMonSession as an ICaptureProvider for CaptureService. It records the ETW session name in the
// `operations` table before launching, watches for the helper ending on its own (provider_failure / rights_denied) and
// reports the stream registry and shutdown facts when stopped.
#include "../../inventory/system_capability_environment.h"
#include "../../storage/store.h"
#include "../providers.h"
#include "presentmon_session.h"

#include <atomic>
#include <memory>
#include <thread>

namespace ludoris::capture::presentmon {

struct PresentMonProviderOptions {
    inventory::EnvironmentConfig environment;       // locates and verifies the pinned binary
    storage::Store* store = nullptr;                // operations row for the ETW session name (optional)
    std::chrono::milliseconds gracefulStopTimeout{10000};
    std::chrono::milliseconds startupGrace{1500};
};

class PresentMonProvider final : public ICaptureProvider {
public:
    explicit PresentMonProvider(PresentMonProviderOptions options);
    ~PresentMonProvider() override;

    std::string name() const override { return "presentmon"; }
    nlohmann::json versions() const override;
    Status start(const ProviderContext& ctx) override;
    ProviderStopReport stop() override;

private:
    void monitor(ProviderContext ctx);
    void finishOperation(bool ok, const std::optional<Error>& error);

    PresentMonProviderOptions options_;
    std::unique_ptr<PresentMonSession> session_;
    std::optional<OperationId> operation_;
    std::thread monitor_;
    std::atomic<bool> stopMonitor_{false};
    std::string binaryPath_;
    ProviderStopReport report_;
    bool stopped_ = false;
};

}  // namespace ludoris::capture::presentmon
