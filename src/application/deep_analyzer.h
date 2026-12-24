#pragma once
// The "Deeper analysis" as the desktop app and the command line run it: the game's own code read with the shipped REA
// for Unity and .NET games, Ghidra (as chosen in Preferences) for other programs, and nothing while the game runs.
#include "../inspection/inspection_service.h"
#include "../storage/store.h"

#include <memory>

namespace ludoris::application {

std::unique_ptr<inspection::IDeepAnalyzer> makeDeepAnalyzer(storage::Store& store);

// Whether this game can be analyzed now, and if not, why. A game whose location was not saved can be, when REA is there:
// its file is asked for when the analysis starts.
MetricStatus deepAnalysisStatus(storage::Store& store, const GameId& game, std::string& reason);

}  // namespace ludoris::application
