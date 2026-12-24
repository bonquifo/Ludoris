#pragma once
// The versioned list of calls that mean something (rules/code_rules.json). Targets are full names, "Type.Method"; a
// target ending in ".*" covers everything under that name.
#include "../../domain/dto/inspection.h"
#include "../../domain/result.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ludoris::inspection::gamecode {

struct CodeRule {
    std::string family, version, label, meaning;
    std::string can;   // completes "the code can ...", for the explanations
    EvidenceArea area = EvidenceArea::Runtime;
    std::vector<std::string> targets;
    std::string ruleId() const { return "code." + family; }
};

class CodeRules {
public:
    static Result<CodeRules> parse(const nlohmann::json& document);
    // The rules compiled into this build.
    static const CodeRules& embedded();

    const std::vector<CodeRule>& rules() const { return rules_; }
    const std::string& version() const { return version_; }
    // The rule a full name belongs to, or null.
    const CodeRule* match(std::string_view fullName) const;

private:
    std::string version_;
    std::vector<CodeRule> rules_;
    std::unordered_map<std::string, std::size_t> exact_;
    std::vector<std::pair<std::string, std::size_t>> prefixes_;   // with the final "."
};

}  // namespace ludoris::inspection::gamecode
