#pragma once
// Deterministic evidence rules (ludoris.inspection_rules/1.0). A rule turns an observation into a clue with a permitted
// conclusion. No rule can produce a CPU/GPU/RAM "bound" classification: the output schema has no field for one.
#include "../domain/dto/inspection.h"
#include "../domain/result.h"
#include "pe_parser.h"

#include <string>
#include <vector>

namespace ludoris::inspection {

enum class MatchType { ImportDll, ImportFn, DelayImportDll, DelayImportFn, FilePresent, FolderPresent, PeField };

struct Rule {
    std::string ruleId;
    std::string version;
    EvidenceArea area = EvidenceArea::Runtime;
    EvidenceStrength strength = EvidenceStrength::Weak;
    std::vector<MatchType> types;
    std::vector<std::string> dlls;        // import_dll / delay_import_dll; optional filter for import_fn
    std::vector<std::string> functions;   // import_fn
    std::vector<std::string> files;       // file_present (glob patterns)
    std::vector<std::string> folders;     // folder_present (glob patterns, backslash separated)
    bool rootOnly = false;                // file/folder patterns must match at the install root
    std::string peField;                  // pe_field: clr_header | protector_section
    int maxEvidence = 8;                  // cap per rule for file/folder matches
    std::string label;
    std::string conclusion;
};

struct RuleSet {
    std::string rulesetVersion;
    std::vector<Rule> rules;
};

// Parses and validates a rules document. Unknown subsystems/match types/strengths are rejected.
Result<RuleSet> parseRuleSet(const nlohmann::json& document);
// The rule set compiled into this build.
const RuleSet& embeddedRuleSet();

// One entry of the folder scan that rules can match.
struct ScanEntry {
    std::string relPath;      // backslash separated, original case, relative to the install root
    bool isDirectory = false;
};

struct EvaluationInput {
    const PeInfo* pe = nullptr;                    // may be null (e.g. PE parse failed)
    std::string exeFileName;                       // the inspected executable's name
    std::string exeRelPath;                        // normally equal to exeFileName
    const std::vector<ScanEntry>* scan = nullptr;  // null = folder scan not performed
};

// Produces evidence rows (ids are assigned by the caller). Order is deterministic.
std::vector<InspectionEvidence> evaluateRules(const RuleSet& rules, const EvaluationInput& input);

// Case-insensitive glob (`*`, `?`) over a whole string.
bool globMatch(const std::string& pattern, const std::string& text);

const char* matchTypeName(MatchType t);

}  // namespace ludoris::inspection
