#pragma once
#include "providers.h"

#include <filesystem>
#include <optional>

namespace ludoris::inventory {

struct EnvironmentConfig {
    // PresentMon console binary. Empty: use the file named by the lock file, next to the lock file
    // (shipped layout: <exe dir>\collectors\PresentMon; repository checkout: third_party\presentmon).
    std::filesystem::path presentMonPath;
    // presentmon.lock.json. Empty: search <exe dir>\collectors\PresentMon, then walk up from the executable looking
    // for third_party\presentmon (repository checkout).
    std::filesystem::path presentMonLockPath;
    // Ghidra install folder (the one holding support\analyzeHeadless.bat). Empty: GHIDRA_INSTALL_DIR, else the shipped one.
    std::filesystem::path ghidraPath;
};

// Production capability environment: token facts, PDH enumeration, PresentMon file verification, Ghidra discovery.
// Nothing here starts a trace session, runs PresentMon or runs Ghidra.
class SystemCapabilityEnvironment final : public ICapabilityEnvironment {
public:
    explicit SystemCapabilityEnvironment(EnvironmentConfig config = {}) : config_(std::move(config)) {}

    Result<TokenFacts> tokenFacts() override;
    ProbeOutcome probePdhCounter(std::string_view englishObject, std::string_view englishCounter) override;
    ProbeOutcome probePresentMonBinary() override;
    ProbeOutcome probeGhidra() override;

private:
    EnvironmentConfig config_;
};

// Pure helper: the PDH wildcard path used to prove a counter exists, e.g. "\GPU Engine(*)\Utilization Percentage".
std::wstring pdhWildcardPath(std::string_view englishObject, std::string_view englishCounter);

}  // namespace ludoris::inventory
