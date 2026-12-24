#pragma once
// Turns a call graph into evidence: which calls that matter the game's code contains, and which of them a per-frame
// function can reach. Says "contains a call to" and "can reach", never what that costs or how often it happens.
#include "code_graph.h"

namespace ludoris::inspection::gamecode {

inline constexpr int kMaxCallDepth = 4;
inline constexpr std::size_t kRowsPerFamily = 12;

// InspectionEvidence::peField of a game code row: how the call is reached.
inline constexpr const char* kPerFrame = "per_frame";               // from a function the engine runs every frame
inline constexpr const char* kPerFrameNamed = "per_frame_named";    // from a function only named like one
inline constexpr const char* kContains = "call";

enum class Engine { Unity, Xna };   // whose per-frame functions to look for

struct FindingsInput {
    Engine engine = Engine::Unity;
    std::vector<std::string> relativePaths;   // of CodeGraph::files, below the game folder
    bool il2cpp = false;                      // calls read from machine code: some are never seen
};

struct CodeFindings {
    std::vector<InspectionEvidence> evidence;
    nlohmann::json counts = nlohmann::json::object();
    std::vector<std::string> notes;
    bool scrambled = false;
};

CodeFindings findCodeFacts(const CodeGraph& graph, const CodeRules& rules, const FindingsInput& input);

}  // namespace ludoris::inspection::gamecode
