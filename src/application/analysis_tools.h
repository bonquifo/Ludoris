#pragma once
// The Preferences screen's "Program analysis tools": which Ghidra and Java folders deeper analysis would use, and why
// one is missing. Choosing a folder checks it before it is saved. Nothing is installed or run.
#include "../storage/store.h"

#include <filesystem>
#include <string>

namespace ludoris::application {

enum class AnalysisTool { Ghidra, Java };

struct ToolState {
    bool ready = false;
    bool saved = false;          // a folder was chosen here (so it can be cleared)
    std::string folder;          // the folder in use, or the saved one that does not work
    std::string detail;          // "Ghidra 12.2", or why it is not usable
};

struct AnalysisTools {
    ToolState ghidra;
    ToolState java;
};

AnalysisTools loadAnalysisTools(storage::Store& store);
// Saves the folder (or its only qualifying child). An error says why the folder cannot be used; nothing is saved then.
Status chooseAnalysisTool(storage::Store& store, AnalysisTool tool, const std::filesystem::path& chosen);
Status clearAnalysisTool(storage::Store& store, AnalysisTool tool);

}  // namespace ludoris::application
