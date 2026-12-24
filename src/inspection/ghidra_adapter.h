#pragma once
// Optional deep analysis through Ghidra (headless, offline, in a private temporary project): the copy that comes with
// Ludoris, or one the player chooses. Nothing is downloaded or installed. See docs/validation/B2.md for the isolation checks.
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
// The Ghidra and the JDK that come with Ludoris: <appDir>\collectors\Ghidra and \Java, else (in a source checkout)
// external\ghidra and external\jdk above appDir. Empty when they are not there, or appDir is empty.
std::filesystem::path shippedGhidra(const std::filesystem::path& appDir);
std::filesystem::path shippedJdk(const std::filesystem::path& appDir);
// Order: explicit override, the shipped JDK, JAVA_HOME, java.exe on PATH, Ghidra's launch.properties
// (JAVA_HOME_OVERRIDE). Must be a JDK (javac present, Ghidra compiles its scripts) whose major version satisfies the
// install. The shipped one comes before the PC's own so that another installed Java cannot get in the way.
Result<JdkInfo> resolveJdk(const GhidraInstall& ghidra, const std::optional<std::filesystem::path>& javaHomeOverride,
                           const std::filesystem::path& appDir = {});
// Locates a Ghidra folder: explicit path, else the GHIDRA_INSTALL_DIR environment variable, else the shipped one.
std::optional<std::filesystem::path> configuredGhidraHome(const std::optional<std::filesystem::path>& explicitPath,
                                                          const std::filesystem::path& appDir = {});

struct GhidraOptions {
    std::optional<std::filesystem::path> ghidraHome;
    std::optional<std::filesystem::path> javaHome;
    std::filesystem::path appDirectory;   // where to look for the shipped copies; empty = do not
    std::chrono::seconds timeout{15 * 60};
    int analysisTimeoutPerFileSeconds = 600;
    int maxCpu = 4;
    int maxFunctionsPerApi = 20;
};

// The options with the folders saved in Preferences (deep.ghidra_path, deep.java_path).
GhidraOptions ghidraOptionsFromPreferences(storage::Store& store, const std::filesystem::path& appDir = {});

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
