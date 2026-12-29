#pragma once
// The game profile screens (file inspection, structure and evidence): what the files show and what they cannot show.
#include "../storage/store.h"
#include "library.h"

#include <map>
#include <string>
#include <vector>

namespace ludoris::application {

// Detected: strong evidence. Possible: only weak clues. Unknown: nothing in the files settles it.
enum class Certainty { Detected, Possible, Unknown };
const char* certaintyText(Certainty certainty);

struct ProfileRow {
    std::string icon;       // catalogue icon name
    std::string title;
    std::string detail;
    Certainty certainty = Certainty::Unknown;
};

struct ReferenceGroup {
    std::string module;                  // "KERNEL32.dll", or "Files in the game folder"
    std::vector<std::string> items;      // imported functions or file names
};

struct CodeArea {
    std::string key;
    std::string icon;
    std::string title;
    std::string summary;
    Certainty certainty = Certainty::Unknown;
    std::string explanation;                // one to four sentences in plain words
    std::vector<ReferenceGroup> references;
    std::vector<std::string> conclusions;   // what the evidence permits saying
    std::string cannotShow;                 // what only a recording could show
};

struct GameProfileView {
    GameCard game;
    bool inspected = false;
    bool failed = false;              // the program could not be read as a Windows executable
    bool partial = false;             // the folder scan stopped early
    std::string inspectedWhen;
    std::vector<std::string> notes;
    std::vector<ProfileRow> rows;
    std::vector<CodeArea> subsystems;
    std::string codeCoverage;          // how much of the game's own code was read; empty when none was asked for
    // The graphics API card; empty title when the files name none.
    std::string graphicsTitle;
    std::vector<std::string> graphicsModules;
};

// The plain name of every inspection rule, by its id.
std::map<std::string, std::string> ruleLabels();

Result<GameProfileView> loadGameProfile(storage::Store& store, const GameId& game, const Now& now);

}  // namespace ludoris::application
