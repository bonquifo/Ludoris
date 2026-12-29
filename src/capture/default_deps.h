#pragma once
// Production wiring of CaptureService: the real PresentMon provider, the real sensor/trace providers, the inventory
// service for capabilities, adapter resolution and hardware snapshots. Used by the CLI and, later, the desktop app.
#include "../inventory/hardware_service.h"
#include "capture_service.h"

#include <memory>

namespace ludoris::capture {

struct SystemDepsOptions {
    inventory::EnvironmentConfig environment;
    bool detailedTraceProviders = true;      // attach the detailed trace provider when the request asks for one
    // Read-only game, Windows and driver settings for the game's program file; recorded with each session.
    std::function<std::vector<std::pair<std::string, nlohmann::json>>(const std::filesystem::path&)> settingsSnapshot;
};

// `hardware` must outlive the returned deps. `store` is the data store the capture writes to.
CaptureDeps makeSystemCaptureDeps(storage::Store& store, std::shared_ptr<inventory::HardwareService> hardware,
                                  const SystemDepsOptions& options = {});

// The adapter to capture: `explicitKey`, else the stored preference, else the only NVIDIA adapter present.
// Errors: not_found / ambiguous (several NVIDIA adapters and no choice) with a plain-language remediation.
Result<GpuInfo> chooseCaptureAdapter(inventory::HardwareService& hardware, const std::optional<std::string>& explicitKey,
                                     const std::optional<std::string>& preferredKey);

}  // namespace ludoris::capture
