#include "deep_analyzer.h"

#include "../capture/process_watcher.h"
#include "../inspection/gamecode/code_layout.h"
#include "../inspection/gamecode/game_code_analyzer.h"
#include "../inspection/ghidra_adapter.h"
#include "../inspection/inspection_service.h"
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
    auto native = std::make_unique<inspection::GhidraAnalyzer>(store.root(), inspection::ghidraOptionsFromPreferences(store, executableDirectory()));
    return std::make_unique<inspection::gamecode::GameCodeAnalyzer>(store.root(), std::move(options), std::move(native));
}

DeepAnalysis deepAnalysisStatus(storage::Store& store, const GameId& game) {
    std::optional<std::string> path;
    {
        auto lock = store.lock();
        if (auto row = storage::games::get(lock.db(), game)) path = row.value().profile.selectedPath;
    }
    DeepAnalysis out;
    if (!path && inspection::discoverRea(executableDirectory())) {
        out.status = MetricStatus::Ok;
        return out;
    }
    const std::filesystem::path executable = path ? pathFromUtf8(*path) : std::filesystem::path();
    if (path)
        out.reader = inspection::gamecode::detectCodeLayout(executable).kind == inspection::gamecode::CodeKind::Native
                         ? DeepReader::Ghidra
                         : DeepReader::GameCode;
    out.status = makeDeepAnalyzer(store)->capabilityStatus(executable, out.reason);
    // The last inspection found the program's code stored encrypted: Ghidra would have nothing to read.
    if (out.status == MetricStatus::Ok && out.reader == DeepReader::Ghidra) {
        inspection::InspectionService service(store);
        if (auto latest = service.latest(game); latest && latest.value()) {
            const auto protection = latest.value()->record.facts.find("protection");
            if (protection != latest.value()->record.facts.end() && protection->is_object() &&
                protection->value("codeStoredEncrypted", false)) {
                out.status = MetricStatus::Unsupported;
                out.reason = "the program\xE2\x80\x99s code is stored encrypted or compressed, so reading the file would find almost "
                             "nothing.";
            }
        }
    }
    return out;
}

}  // namespace ludoris::application
