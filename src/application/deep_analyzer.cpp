#include "deep_analyzer.h"

#include "../capture/process_watcher.h"
#include "../inspection/gamecode/game_code_analyzer.h"
#include "../inspection/ghidra_adapter.h"
#include "../platform/app_paths.h"
#include "../platform/text.h"
#include "../storage/repositories.h"

namespace ludoris::application {

std::unique_ptr<inspection::IDeepAnalyzer> makeDeepAnalyzer(storage::Store& store) {
    inspection::gamecode::GameCodeOptions options;
    options.appDirectory = executableDirectory();
    options.isRunning = [](const std::filesystem::path& executable) {
        return capture::programIsRunning(executable, *capture::makeSystemProcessApi());
    };
    auto native = std::make_unique<inspection::GhidraAnalyzer>(store.root(), inspection::ghidraOptionsFromPreferences(store));
    return std::make_unique<inspection::gamecode::GameCodeAnalyzer>(store.root(), std::move(options), std::move(native));
}

MetricStatus deepAnalysisStatus(storage::Store& store, const GameId& game, std::string& reason) {
    std::optional<std::string> path;
    {
        auto lock = store.lock();
        if (auto row = storage::games::get(lock.db(), game)) path = row.value().profile.selectedPath;
    }
    if (!path && inspection::discoverRea(executableDirectory())) {
        reason.clear();
        return MetricStatus::Ok;
    }
    return makeDeepAnalyzer(store)->capabilityStatus(path ? pathFromUtf8(*path) : std::filesystem::path(), reason);
}

}  // namespace ludoris::application
