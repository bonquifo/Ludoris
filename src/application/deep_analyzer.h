#pragma once
// The "Deeper analysis" as the desktop app and the command line run it: the game's own code read with the shipped REA
// for Unity and .NET games, Ghidra (as chosen in Preferences) for other programs, and nothing while the game runs.
#include "../inspection/inspection_service.h"
#include "../storage/store.h"

#include <memory>

namespace ludoris::application {

std::unique_ptr<inspection::IDeepAnalyzer> makeDeepAnalyzer(storage::Store& store);

// What would read this game: its own code files (Unity and .NET), Ghidra, or not known until its file is chosen.
enum class DeepReader { GameCode, Ghidra, Unknown };

struct DeepAnalysis {
    MetricStatus status = MetricStatus::Unsupported;
    std::string reason;                              // why not, when status is not Ok
    DeepReader reader = DeepReader::Unknown;
};

// Whether this game can be analyzed now, and by what. A game whose location was not saved can be, when REA is there: its
// file is asked for when the analysis starts.
DeepAnalysis deepAnalysisStatus(storage::Store& store, const GameId& game);

}  // namespace ludoris::application
