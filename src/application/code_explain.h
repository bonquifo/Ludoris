#pragma once
// Plain words for what the files of a game show, one area of the profile at a time. A pure function of the stored
// evidence, so better wording reaches old inspections too. It says what the code can do and what the files contain,
// never how often anything runs or what it costs, and it gives no advice.
#include "../domain/dto/inspection.h"
#include "../inspection/gamecode/code_rules.h"

#include <map>
#include <string>
#include <vector>

namespace ludoris::application {

// What the analysis counted for one family of calls, for builds whose names are scrambled.
struct CodeCount {
    std::string family;
    int total = 0, perFrame = 0;
};

struct AreaFacts {
    std::string area;                                   // the profile's area key, e.g. "memory"
    std::vector<const InspectionEvidence*> evidence;    // this area's rows only
    std::vector<CodeCount> scrambled;                   // only when names are scrambled
};

// One to four sentences. `labels` names the rules that are not about game code.
std::vector<std::string> explainArea(const AreaFacts& facts, const inspection::gamecode::CodeRules& rules,
                                     const std::map<std::string, std::string>& labels);

}  // namespace ludoris::application
