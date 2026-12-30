#pragma once
// GAME_PAGE_PLAN WP6 C: what is known about a Unity or Unreal game, for "How it works": the facts read from its files at the
// latest inspection, and the recognized values of its own log from the latest recording that has one.
#include "../storage/repositories.h"
#include "../storage/store.h"

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ludoris::application {

struct EngineLine {
    std::string area;       // build | scripting | rendering | loading | libraries | settings | log
    std::string text;
    std::string how;        // where it was read
    bool observed = true;   // false: inferred (likely)
};

struct EngineSection {
    std::string engine;     // unity | unreal; empty when the files show neither
    std::vector<EngineLine> lines;
};

// The sentences for one recorded log, as stored (see inspection::engine::readEngineLog).
std::vector<EngineLine> engineLogLines(const nlohmann::json& log);

Result<EngineSection> engineSection(storage::Store& store, const GameId& game);
void to_json(nlohmann::json& j, const EngineSection& section);

}  // namespace ludoris::application
