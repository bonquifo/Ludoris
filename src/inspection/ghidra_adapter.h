#pragma once
// Optional deep analysis through the user's own Ghidra installation (headless, offline, in a private temporary project).
// Ludoris never installs Ghidra or a JDK; it only discovers them. See docs/validation/B2.md for the isolation checks.
#include "deep_export.h"
#include "inspection_service.h"

#include "../storage/data_root.h"

#include <chrono>
#include <optional>

namespace ludoris::inspection {

struct GhidraInstall {
    std::filesystem::path home;
    std::string version;                 // e.g. "12.2"
    std::filesystem::path analyzeHeadless;
    int requiredJavaMajor = 0;
};
struct JdkInfo {
    std::filesystem::path home;
    int major = 0;
    std::string version;
};

// `home` = folder containing support\analyzeHeadless.bat and Ghidra\application.properties. Supported: 12.0 to 12.x.
Result<GhidraInstall> discoverGhidra(const std::filesystem::path& home);
// The JDK at `home`: bin\javac.exe and a release file naming its version. Does not run anything.
Result<JdkInfo> describeJdk(const std::filesystem::path& home);
// What a player chose in a folder picker: `chosen` itself, else its only child folder that qualifies (JDK and Ghidra ZIPs
// unpack into a nested folder). `requiredJavaMajor` 0 accepts any JDK.
Result<GhidraInstall> chooseGhidraFolder(const std::filesystem::path& chosen);
Result<JdkInfo> chooseJdkFolder(const std::filesystem::path& chosen, int requiredJavaMajor);
// Order: explicit override, JAVA_HOME, java.exe on PATH, Ghidra's launch.properties (JAVA_HOME_OVERRIDE). Must be a JDK
// (javac present, Ghidra compiles its scripts) whose major version satisfies the install.
Result<JdkInfo> resolveJdk(const GhidraInstall& ghidra, const std::optional<std::filesystem::path>& javaHomeOverride);
// Locates a Ghidra folder: explicit path, else the GHIDRA_INSTALL_DIR environment variable.
std::optional<std::filesystem::path> configuredGhidraHome(const std::optional<std::filesystem::path>& explicitPath);

struct GhidraOptions {
    std::optional<std::filesystem::path> ghidraHome;
    std::optional<std::filesystem::path> javaHome;
    std::chrono::seconds timeout{15 * 60};
    int analysisTimeoutPerFileSeconds = 600;
    int maxCpu = 4;
    int maxFunctionsPerApi = 20;
};

// The options with the folders saved in Preferences (deep.ghidra_path, deep.java_path).
GhidraOptions ghidraOptionsFromPreferences(storage::Store& store);

class GhidraAnalyzer final : public IDeepAnalyzer {
public:
    GhidraAnalyzer(const storage::DataRoot& root, GhidraOptions options) : root_(root), options_(std::move(options)) {}

    MetricStatus capabilityStatus(const std::filesystem::path& executable, std::string& reason) const override;
    Result<DeepOutcome> analyze(const std::filesystem::path& executable, const std::string& sha256, std::stop_token stop) override;

private:
    const storage::DataRoot& root_;
    GhidraOptions options_;
};

}  // namespace ludoris::inspection
