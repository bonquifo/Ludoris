#pragma once
// The Preferences screen's "Program analysis tools": which Ghidra and Java folders deeper analysis would use (the ones
// that come with Ludoris unless the player chose others), and why one is missing. Choosing a folder checks it before it
// is saved. Nothing is installed or run.
#include "../storage/store.h"

#include <filesystem>
#include <string>

namespace ludoris::application {

enum class AnalysisTool { Ghidra, Java };

struct ToolState {
    bool ready = false;
    bool saved = false;          // a folder was chosen here (so it can be cleared)
    bool shipped = false;        // the copy that comes with Ludoris is in use
    std::string folder;          // the folder in use, or the saved one that does not work
    std::string detail;          // "Ghidra 12.2", or why it is not usable
};

struct AnalysisTools {
    ToolState ghidra;
    ToolState java;
};

// `appDir` is where the shipped copies are looked for; empty means there are none.
AnalysisTools loadAnalysisTools(storage::Store& store, const std::filesystem::path& appDir);
// Saves the folder (or its only qualifying child). An error says why the folder cannot be used; nothing is saved then.
Status chooseAnalysisTool(storage::Store& store, AnalysisTool tool, const std::filesystem::path& chosen,
                          const std::filesystem::path& appDir);
Status clearAnalysisTool(storage::Store& store, AnalysisTool tool);

}  // namespace ludoris::application
