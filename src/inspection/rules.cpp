#include "rules.h"

#include "../platform/uuid_gen.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace ludoris::inspection {

extern const char* const kEmbeddedRulesJson;

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

Error invalidRules(const std::string& why) {
    return makeError(ErrorCode::SchemaMismatch, Subsystem::Inspection, "The inspection rule table is invalid.", why);
}

std::vector<std::string> stringList(const nlohmann::json& j, const char* key) {
    std::vector<std::string> out;
    const auto it = j.find(key);
    if (it == j.end()) return out;
    if (it->is_string()) out.push_back(it->get<std::string>());
    else if (it->is_array())
        for (const auto& v : *it)
            if (v.is_string()) out.push_back(v.get<std::string>());
    return out;
}

std::vector<std::string> splitPath(const std::string& p) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : p) {
        if (c == '\\' || c == '/') {
            if (!cur.empty()) parts.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

// Pattern components must match the trailing components of the path (or all of them when rootOnly).
bool pathMatches(const std::string& pattern, const std::string& relPath, bool rootOnly) {
    const auto pat = splitPath(pattern);
    const auto path = splitPath(relPath);
    if (pat.empty() || pat.size() > path.size()) return false;
    if (rootOnly && pat.size() != path.size()) return false;
    const std::size_t base = path.size() - pat.size();
    for (std::size_t i = 0; i < pat.size(); ++i)
        if (!globMatch(pat[i], path[base + i])) return false;
    return true;
}

}  // namespace

bool globMatch(const std::string& pattern, const std::string& text) {
    const std::string p = lower(pattern);
    const std::string t = lower(text);
    std::size_t pi = 0, ti = 0, star = std::string::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            mark = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

const char* matchTypeName(MatchType t) {
    switch (t) {
        case MatchType::ImportDll: return "import_dll";
        case MatchType::ImportFn: return "import_fn";
        case MatchType::DelayImportDll: return "delay_import_dll";
        case MatchType::DelayImportFn: return "delay_import_fn";
        case MatchType::FilePresent: return "file_present";
        case MatchType::FolderPresent: return "folder_present";
        case MatchType::PeField: return "pe_field";
    }
    return "";
}

static std::optional<MatchType> parseMatchType(const std::string& s) {
    for (MatchType t : {MatchType::ImportDll, MatchType::ImportFn, MatchType::DelayImportDll, MatchType::DelayImportFn,
                        MatchType::FilePresent, MatchType::FolderPresent, MatchType::PeField})
        if (s == matchTypeName(t)) return t;
    return std::nullopt;
}

Result<RuleSet> parseRuleSet(const nlohmann::json& doc) {
    if (!doc.is_object() || doc.value("schema", "") != "ludoris.inspection_rules/1.0") return invalidRules("unsupported rules schema");
    RuleSet set;
    set.rulesetVersion = doc.value("rulesetVersion", "");
    if (set.rulesetVersion.empty()) return invalidRules("missing rulesetVersion");
    const auto it = doc.find("rules");
    if (it == doc.end() || !it->is_array()) return invalidRules("missing rules array");

    static const std::set<std::string> allowedKeys = {"ruleId", "version", "subsystem", "strength", "match", "label", "conclusion"};
    static const std::set<std::string> allowedMatchKeys = {"type", "dll", "fn", "file", "folder", "where", "field", "maxEvidence"};
    std::set<std::string> ids;
    for (const auto& r : *it) {
        if (!r.is_object()) return invalidRules("a rule is not an object");
        for (auto k = r.begin(); k != r.end(); ++k)
            if (!allowedKeys.count(k.key())) return invalidRules("unknown rule field '" + k.key() + "' (rules cannot carry classifications)");
        Rule rule;
        rule.ruleId = r.value("ruleId", "");
        rule.version = r.value("version", "");
        if (rule.ruleId.empty() || rule.version.empty()) return invalidRules("a rule lacks ruleId or version");
        if (!ids.insert(rule.ruleId).second) return invalidRules("duplicate ruleId " + rule.ruleId);
        const auto area = parseEnum<EvidenceArea>(r.value("subsystem", ""));
        if (!area) return invalidRules("rule " + rule.ruleId + ": unknown subsystem");
        rule.area = *area;
        const auto strength = parseEnum<EvidenceStrength>(r.value("strength", ""));
        if (!strength || *strength == EvidenceStrength::None) return invalidRules("rule " + rule.ruleId + ": strength must be strong or weak");
        rule.strength = *strength;
        rule.label = r.value("label", "");
        rule.conclusion = r.value("conclusion", "");
        if (rule.label.empty() || rule.conclusion.empty()) return invalidRules("rule " + rule.ruleId + " needs a label and a permitted conclusion");
        const auto m = r.find("match");
        if (m == r.end() || !m->is_object()) return invalidRules("rule " + rule.ruleId + " has no match");
        for (auto k = m->begin(); k != m->end(); ++k)
            if (!allowedMatchKeys.count(k.key())) return invalidRules("rule " + rule.ruleId + ": unknown match field '" + k.key() + "'");
        for (const auto& t : stringList(*m, "type")) {
            const auto mt = parseMatchType(t);
            if (!mt) return invalidRules("rule " + rule.ruleId + ": unknown match type '" + t + "'");
            rule.types.push_back(*mt);
        }
        if (rule.types.empty()) return invalidRules("rule " + rule.ruleId + " has no match type");
        rule.dlls = stringList(*m, "dll");
        for (auto& d : rule.dlls) d = lower(d);
        rule.functions = stringList(*m, "fn");
        rule.files = stringList(*m, "file");
        rule.folders = stringList(*m, "folder");
        rule.rootOnly = m->value("where", "any") == "root";
        rule.peField = m->value("field", "");
        rule.maxEvidence = m->value("maxEvidence", 8);
        if (rule.maxEvidence < 1 || rule.maxEvidence > 100) return invalidRules("rule " + rule.ruleId + ": maxEvidence out of range");
        for (MatchType t : rule.types) {
            const bool ok = ((t == MatchType::ImportDll || t == MatchType::DelayImportDll) && !rule.dlls.empty()) ||
                            ((t == MatchType::ImportFn || t == MatchType::DelayImportFn) && !rule.functions.empty()) ||
                            (t == MatchType::FilePresent && !rule.files.empty()) || (t == MatchType::FolderPresent && !rule.folders.empty()) ||
                            (t == MatchType::PeField && (rule.peField == "clr_header" || rule.peField == "protector_section"));
            if (!ok) return invalidRules("rule " + rule.ruleId + ": match type " + matchTypeName(t) + " lacks its operands");
        }
        set.rules.push_back(std::move(rule));
    }
    if (set.rules.empty()) return invalidRules("no rules");
    return set;
}

const RuleSet& embeddedRuleSet() {
    static const RuleSet set = [] {
        auto doc = nlohmann::json::parse(kEmbeddedRulesJson, nullptr, false);
        auto parsed = parseRuleSet(doc);
        if (!parsed) {
            // The rule table is compiled in and covered by tests; an invalid one is a build defect, not a runtime condition.
            return RuleSet{};
        }
        return std::move(parsed).value();
    }();
    return set;
}

namespace {

struct Emitter {
    const Rule& rule;
    std::vector<InspectionEvidence>& out;

    InspectionEvidence& add(const std::string& source, const std::string& observed, const std::string& explanation) {
        InspectionEvidence e;
        e.id = newId<EvidenceTag>();
        e.area = rule.area;
        e.source = source;
        e.strength = rule.strength;
        e.observed = observed;
        e.status = MetricStatus::Ok;
        e.ruleId = rule.ruleId;
        e.ruleVersion = rule.version;
        e.conclusion = rule.conclusion;
        e.explanation = explanation;
        out.push_back(std::move(e));
        return out.back();
    }
};

bool dllMatches(const std::vector<std::string>& dlls, const std::string& module) {
    if (dlls.empty()) return true;
    const std::string m = lower(module);
    return std::find(dlls.begin(), dlls.end(), m) != dlls.end();
}

}  // namespace

std::vector<InspectionEvidence> evaluateRules(const RuleSet& rules, const EvaluationInput& in) {
    std::vector<InspectionEvidence> out;
    std::vector<ScanEntry> fallbackEntries;
    const std::vector<ScanEntry>* entries = in.scan;
    if (!entries) {
        fallbackEntries.push_back({in.exeRelPath.empty() ? in.exeFileName : in.exeRelPath, false});
        entries = &fallbackEntries;
    }

    for (const Rule& rule : rules.rules) {
        Emitter emit{rule, out};
        for (MatchType type : rule.types) {
            switch (type) {
                case MatchType::ImportDll:
                case MatchType::DelayImportDll: {
                    if (!in.pe) break;
                    const bool delay = type == MatchType::DelayImportDll;
                    for (const auto& mod : delay ? in.pe->delayImports : in.pe->imports) {
                        if (!dllMatches(rule.dlls, mod.name) || rule.dlls.empty()) continue;
                        auto& e = emit.add(delay ? "pe_delay_import" : "pe_import", std::string(delay ? "delay-imports " : "imports ") + mod.name,
                                           rule.label + ": the program " + (delay ? "delay-loads " : "imports ") + mod.name + ".");
                        e.moduleName = mod.name;
                        e.peField = delay ? "DelayImportDescriptor[" + std::to_string(mod.descriptorIndex) + "].DllNameRVA"
                                          : "ImportDescriptor[" + std::to_string(mod.descriptorIndex) + "].Name";
                        e.fileOffset = mod.descriptorFileOffset;
                        e.rva = mod.descriptorRva;
                    }
                    break;
                }
                case MatchType::ImportFn:
                case MatchType::DelayImportFn: {
                    if (!in.pe) break;
                    const bool delay = type == MatchType::DelayImportFn;
                    for (const auto& mod : delay ? in.pe->delayImports : in.pe->imports) {
                        if (!dllMatches(rule.dlls, mod.name)) continue;
                        for (const auto& fn : mod.functions) {
                            if (fn.name.empty() || std::find(rule.functions.begin(), rule.functions.end(), fn.name) == rule.functions.end()) continue;
                            auto& e = emit.add(delay ? "pe_delay_import" : "pe_import", mod.name + "!" + fn.name,
                                               rule.label + ": " + fn.name + " is " + (delay ? "delay-imported" : "imported") + " from " + mod.name + ".");
                            e.moduleName = mod.name;
                            e.peField = std::string(delay ? "DelayImportThunk" : "ImportThunk") + "[" + std::to_string(mod.descriptorIndex) + "]";
                            e.fileOffset = fn.thunkFileOffset;
                            e.rva = fn.thunkRva;
                        }
                    }
                    break;
                }
                case MatchType::FilePresent:
                case MatchType::FolderPresent: {
                    const bool wantDir = type == MatchType::FolderPresent;
                    const auto& patterns = wantDir ? rule.folders : rule.files;
                    int count = 0;
                    for (const auto& entry : *entries) {
                        if (entry.isDirectory != wantDir) continue;
                        bool hit = false;
                        for (const auto& p : patterns) hit = hit || pathMatches(p, entry.relPath, rule.rootOnly);
                        if (!hit) continue;
                        if (++count > rule.maxEvidence) break;
                        auto& e = emit.add("file_scan", std::string(wantDir ? "folder present: " : "file present: ") + entry.relPath,
                                           rule.label + ": found in the selected install folder.");
                        e.fileRelpath = entry.relPath;
                        const auto parts = splitPath(entry.relPath);
                        e.moduleName = parts.empty() ? entry.relPath : parts.back();
                    }
                    break;
                }
                case MatchType::PeField: {
                    if (!in.pe) break;
                    if (rule.peField == "clr_header" && in.pe->isManaged) {
                        auto& e = emit.add("pe_header", "CLR runtime header present", rule.label + ": the CLR data directory (index 14) is non-empty.");
                        e.peField = "OptionalHeader.DataDirectory[14]";
                    } else if (rule.peField == "protector_section") {
                        for (const auto& m : in.pe->protectorMarkers) {
                            auto& e = emit.add("pe_section", "section '" + m.sectionName + "' (" + m.family + "-style name)",
                                               rule.label + ": a section is named like " + m.family + " output; this is weak evidence only.");
                            e.moduleName = m.sectionName;
                            e.peField = "SectionHeader.Name";
                        }
                    }
                    break;
                }
            }
        }
    }
    return out;
}

}  // namespace ludoris::inspection
