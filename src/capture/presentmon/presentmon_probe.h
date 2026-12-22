#pragma once
// B3.4: preflight for the PresentMon provider. Reuses the inventory's verification of the pinned binary (SHA-256 against
// presentmon.lock.json and an Intel Authenticode signature) and its token facts. NOTHING here starts PresentMon or an
// ETW session: it reads files, the process token and the list of running sessions.
#include "../../inventory/system_capability_environment.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::capture::presentmon {

struct PresentMonProbe {
    inventory::ProbeOutcome binary;               // Ok only when hash and signature verified
    std::filesystem::path binaryPath;             // resolved location (empty when it could not be resolved)
    std::optional<TokenFacts> token;
    MetricStatus rightsStatus = MetricStatus::NotCollected;   // ok / denied / invalid
    std::string rightsReason;
    // Same meaning as the `frames.presentmon` capability: Ok only when the binary is verified AND tracing rights exist.
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
    // Whether a capture could be started right now: status Ok and a free trace-session slot. Never starts anything.
    bool canStartSession = false;
    std::string canStartReason;
    std::vector<std::string> leftoverSessions;    // running sessions named Ludoris-PM-* (to be recovered by the lead)
    std::optional<std::size_t> activeSessionCount;   // all running ETW sessions on the machine, when listing is allowed
};
void to_json(nlohmann::json& j, const PresentMonProbe& p);

inline constexpr std::size_t kEtwSessionLimit = 64;   // Windows allows 64 concurrent trace sessions

// Resolves the PresentMon binary named by the lock file (same discovery as the inventory probe).
Result<std::filesystem::path> resolvePresentMonBinary(const inventory::EnvironmentConfig& config);

// Verifies the binary exactly like the inventory probe. Ok, or an error naming why it must not be used.
Status verifyPresentMonBinary(const inventory::EnvironmentConfig& config);

PresentMonProbe probePresentMon(inventory::ICapabilityEnvironment& environment, const inventory::EnvironmentConfig& config);
// Convenience: the production environment.
PresentMonProbe probePresentMon(const inventory::EnvironmentConfig& config = {});

}  // namespace ludoris::capture::presentmon
