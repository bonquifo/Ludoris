#pragma once
// "Deeper analysis" for one game: Unity and .NET games keep their own code in files REA can read; for any other program
// the native analyzer (Ghidra) is used. Reads files only, and refuses while the game is running.
#include "../inspection_service.h"
#include "../rea/rea_report.h"
#include "code_layout.h"

#include "../../storage/data_root.h"

#include <chrono>
#include <functional>
#include <memory>

namespace ludoris::inspection::gamecode {

struct GameCodeOptions {
    std::filesystem::path appDirectory;                              // REA is looked for from here
    std::function<bool(const std::filesystem::path&)> isRunning;     // is this program running right now
    std::chrono::milliseconds budget{std::chrono::minutes(5)};       // for all files of one analysis
    std::chrono::milliseconds perFile{std::chrono::seconds(120)};
    IReaRunner* runner = nullptr;                                    // tests supply their own; else the shipped REA
};

class GameCodeAnalyzer final : public IDeepAnalyzer {
public:
    GameCodeAnalyzer(const storage::DataRoot& root, GameCodeOptions options, std::unique_ptr<IDeepAnalyzer> native)
        : root_(root), options_(std::move(options)), native_(std::move(native)) {}

    MetricStatus capabilityStatus(const std::filesystem::path& executable, std::string& reason) const override;
    Result<DeepOutcome> analyze(const std::filesystem::path& executable, const std::string& sha256, std::stop_token stop) override;

private:
    const storage::DataRoot& root_;
    GameCodeOptions options_;
    std::unique_ptr<IDeepAnalyzer> native_;
};

}  // namespace ludoris::inspection::gamecode
