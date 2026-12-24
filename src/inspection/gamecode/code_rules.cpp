#include "code_rules.h"

#include <set>
#include <stdexcept>

namespace ludoris::inspection {
extern const char* const kEmbeddedCodeRulesJson;
}

namespace ludoris::inspection::gamecode {

namespace {

Error invalid(const std::string& detail) {
    return makeError(ErrorCode::ValidationFailed, Subsystem::Inspection, "The game code rules are not valid.", detail);
}

}  // namespace

Result<CodeRules> CodeRules::parse(const nlohmann::json& document) {
    try {
        if (document.at("schema").get<std::string>() != "ludoris.code_rules/1.0") return invalid("unknown schema");
        CodeRules out;
        out.version_ = document.at("rulesetVersion").get<std::string>();
        std::set<std::string> families;
        for (const auto& r : document.at("rules")) {
            CodeRule rule;
            rule.family = r.at("family").get<std::string>();
            rule.version = r.at("version").get<std::string>();
            rule.label = r.at("label").get<std::string>();
            rule.meaning = r.at("meaning").get<std::string>();
            rule.can = r.at("can").get<std::string>();
            const auto area = parseEnum<EvidenceArea>(r.at("subsystem").get<std::string>());
            if (!area) return invalid("unknown subsystem in " + rule.family);
            rule.area = *area;
            rule.targets = r.at("targets").get<std::vector<std::string>>();
            if (rule.family.empty() || rule.label.empty() || rule.meaning.empty() || rule.can.empty() || rule.targets.empty())
                return invalid("incomplete rule " + rule.family);
            if (!families.insert(rule.family).second) return invalid("duplicate family " + rule.family);
            const std::size_t index = out.rules_.size();
            for (const auto& target : rule.targets) {
                if (target.size() > 2 && target.compare(target.size() - 2, 2, ".*") == 0)
                    out.prefixes_.emplace_back(target.substr(0, target.size() - 1), index);
                else if (!out.exact_.emplace(target, index).second)
                    return invalid("target listed twice: " + target);
            }
            out.rules_.push_back(std::move(rule));
        }
        return out;
    } catch (const nlohmann::json::exception& e) {
        return invalid(e.what());
    }
}

const CodeRules& CodeRules::embedded() {
    static const CodeRules rules = [] {
        auto parsed = parse(nlohmann::json::parse(kEmbeddedCodeRulesJson));
        if (!parsed) throw std::logic_error("embedded code rules: " + parsed.error().technicalDetail);
        return std::move(parsed.value());
    }();
    return rules;
}

const CodeRule* CodeRules::match(std::string_view fullName) const {
    if (const auto it = exact_.find(std::string(fullName)); it != exact_.end()) return &rules_[it->second];
    for (const auto& [prefix, index] : prefixes_)
        if (fullName.substr(0, prefix.size()) == prefix) return &rules_[index];
    return nullptr;
}

}  // namespace ludoris::inspection::gamecode
