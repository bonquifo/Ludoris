#pragma once
// Capture setup (screen 07): turns the player's choices and saved limits into the request the capture service takes.
#include "../capture/capture_service.h"
#include "../inventory/hardware_service.h"
#include "../storage/store.h"

#include <optional>
#include <string>

namespace ludoris::application {

struct CaptureChoices {
    GameId game;
    TestConditions conditions;
    bool hardwareCounters = true;
    bool detailedTrace = false;
    bool acceptedDisclosure = false;    // of the system-wide listening a detailed trace needs
    bool stopOnExit = true;
    bool overlay = false;                   // the live readout is shown over the game
    std::optional<int> armTimeoutSeconds;   // instead of the saved limit: a game already seen running is not waited for long
};

struct CaptureLimits {
    int sampleIntervalMs = 1000;
    int recordLimitSeconds = 0;   // 0 = until the game closes
    int detailedLimitSeconds = 120;
    int armTimeoutSeconds = 600;
    std::int64_t maxSpoolBytes = 2048LL * 1024 * 1024;
    bool retainRaw = false;
};
CaptureLimits captureLimits(storage::Store& store);   // from preferences, else the defaults
// Whether any inspection of the game found an anti-cheat component (then its threads are not opened).
bool hasAntiCheatEvidence(storage::Store& store, const GameId& game);

// The adapter is the player's saved choice, else the only NVIDIA card; fails when that is not decidable.
Result<CaptureRequest> captureRequest(storage::Store& store, inventory::HardwareService& hardware, const CaptureChoices& choices);

// Missing capability means recording is unavailable on this PC, not that a choice needs fixing.
bool captureUnavailable(const capture::PreflightReport& report);

}  // namespace ludoris::application
