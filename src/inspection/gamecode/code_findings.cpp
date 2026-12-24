#include "code_findings.h"

#include "../../platform/uuid_gen.h"

#include <algorithm>
#include <deque>
#include <map>
#include <set>

namespace ludoris::inspection::gamecode {

namespace {

constexpr const char* kIl2cppLimit =
    " Calls made through pointers, interfaces, generic code or code the compiler merged into its caller are not seen.";
constexpr std::size_t kMinimumClassesToJudge = 20;

bool unreadableName(const std::string& name) {
    if (safeName(name) != name) return true;
    for (std::size_t i = 0; i + 2 < name.size(); ++i) {
        const auto a = static_cast<unsigned char>(name[i]), b = static_cast<unsigned char>(name[i + 1]);
        if (a == 0xEF && b == 0xBF && static_cast<unsigned char>(name[i + 2]) == 0xBD) return true;   // U+FFFD
        if (a == 0xEE || (a == 0xEF && b <= 0xA3)) return true;                                      // private use area
    }
    return false;
}

bool scrambledNames(const std::vector<std::string>& names) {
    if (names.size() < kMinimumClassesToJudge) return false;
    std::size_t bad = 0;
    for (const auto& n : names) {
        std::size_t characters = 0;
        for (const char c : n)
            if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++characters;
        if (characters <= 2 || unreadableName(n)) ++bad;
    }
    return bad * 10 >= names.size() * 4;
}

bool perFrameName(const CodeNode& node, Engine engine) {
    if (node.deferred) return false;
    if (engine == Engine::Xna) return node.takesGameTime && (node.name == "Update" || node.name == "Draw");
    return node.name == "Update" || node.name == "LateUpdate" || node.name == "FixedUpdate" || node.name == "OnGUI" ||
           node.name == "OnRenderImage";
}

// Classes whose constructors lead to the engine's base class: the engine really does call their per-frame functions.
class Confirmed {
public:
    Confirmed(const CodeGraph& graph, Engine engine) : graph_(graph), engine_(engine) {
        for (std::uint32_t i = 0; i < graph.nodes.size(); ++i)
            if (graph.nodes[i].name == ".ctor") constructors_[graph.nodes[i].type].push_back(i);
    }
    bool operator()(const std::string& type) {
        if (const auto it = known_.find(type); it != known_.end()) return it->second;
        bool found = false;
        std::vector<std::uint32_t> open;
        std::set<std::uint32_t> seen;
        if (const auto it = constructors_.find(type); it != constructors_.end()) open = it->second;
        while (!open.empty() && !found && seen.size() < 64) {
            const std::uint32_t id = open.back();
            open.pop_back();
            if (!seen.insert(id).second) continue;
            const CodeNode& node = graph_.nodes[id];
            for (const auto& e : node.externals) found = found || base(e.target);
            for (const std::uint32_t next : node.calls)
                if (graph_.nodes[next].name == ".ctor") open.push_back(next);
        }
        known_.emplace(type, found);
        return found;
    }

private:
    bool base(const std::string& target) const {
        if (engine_ == Engine::Unity) return target == "UnityEngine.MonoBehaviour..ctor";
        return target == "Microsoft.Xna.Framework.Game..ctor" || target == "Microsoft.Xna.Framework.GameComponent..ctor" ||
               target == "Microsoft.Xna.Framework.DrawableGameComponent..ctor";
    }
    const CodeGraph& graph_;
    Engine engine_;
    std::map<std::string, std::vector<std::uint32_t>> constructors_;
    std::map<std::string, bool> known_;
};

struct Row {
    const CodeRule* rule = nullptr;
    int reach = 2;                       // 0 per frame, 1 named like per frame, 2 a call
    std::vector<std::uint32_t> path;     // functions, the last one holding the call
    ExternalCall call;
    std::string observed;
};

const char* reachName(int reach) { return reach == 0 ? kPerFrame : reach == 1 ? kPerFrameNamed : kContains; }

std::string conclusion(const Row& row) {
    if (row.reach == 0) return "A function that runs every frame can reach " + row.call.shown + ".";
    if (row.reach == 1)
        return "A function named like a per-frame one can reach " + row.call.shown +
               "; it is not confirmed that the engine calls it every frame.";
    return "The game's code contains a call to " + row.call.shown + ".";
}

}  // namespace

CodeFindings findCodeFacts(const CodeGraph& graph, const CodeRules& rules, const FindingsInput& input) {
    CodeFindings out;
    Confirmed confirmed(graph, input.engine);

    // family -> observed path -> row, so that overloads and repeated calls make one row.
    std::map<std::string, std::map<std::string, Row>> families;
    const auto addRow = [&](Row row) {
        for (const std::uint32_t id : row.path) row.observed += graph.nodes[id].label + " > ";
        row.observed += row.call.shown;
        auto& slot = families[row.rule->family][row.observed];
        if (!slot.rule || row.reach < slot.reach) slot = std::move(row);
    };

    // Shortest paths from each per-frame function, at most kMaxCallDepth calls long (the last one is the call itself).
    std::set<std::pair<std::uint32_t, std::string>> reached;   // (function, called) already shown from a per-frame one
    std::uint64_t perFrameFunctions = 0;
    for (std::uint32_t entry = 0; entry < graph.nodes.size(); ++entry) {
        if (!perFrameName(graph.nodes[entry], input.engine)) continue;
        ++perFrameFunctions;
        const int reach = confirmed(graph.nodes[entry].type) ? 0 : 1;
        std::map<std::uint32_t, std::uint32_t> from{{entry, entry}};
        std::deque<std::pair<std::uint32_t, int>> open{{entry, 0}};
        std::set<std::string> found;
        while (!open.empty()) {
            const auto [id, depth] = open.front();
            open.pop_front();
            for (const auto& call : graph.nodes[id].externals) {
                const CodeRule* rule = rules.match(call.target);
                if (!rule || !found.insert(call.target).second) continue;
                Row row{rule, reach, {}, call, {}};
                for (std::uint32_t at = id;; at = from[at]) {
                    row.path.insert(row.path.begin(), at);
                    if (at == entry) break;
                }
                reached.emplace(id, call.target);
                addRow(std::move(row));
            }
            if (depth + 1 >= kMaxCallDepth) continue;
            for (const std::uint32_t next : graph.nodes[id].calls)
                if (!graph.nodes[next].deferred && from.emplace(next, id).second) open.emplace_back(next, depth + 1);
        }
    }
    for (std::uint32_t id = 0; id < graph.nodes.size(); ++id)
        for (const auto& call : graph.nodes[id].externals) {
            const CodeRule* rule = rules.match(call.target);
            if (rule && !reached.count({id, call.target})) addRow({rule, 2, {id}, call, {}});
        }

    out.scrambled = scrambledNames(graph.classNames);
    nlohmann::json familyCounts = nlohmann::json::object();
    for (const auto& rule : rules.rules()) {
        const auto it = families.find(rule.family);
        if (it == families.end()) continue;
        std::vector<const Row*> rows;
        for (const auto& [observed, row] : it->second) rows.push_back(&row);
        std::sort(rows.begin(), rows.end(), [](const Row* a, const Row* b) {
            if (a->reach != b->reach) return a->reach < b->reach;
            if (a->path.size() != b->path.size()) return a->path.size() < b->path.size();
            return a->observed < b->observed;
        });
        const auto perFrame = std::count_if(rows.begin(), rows.end(), [](const Row* r) { return r->reach < 2; });
        const std::size_t shown = out.scrambled ? 0 : std::min(rows.size(), kRowsPerFamily);
        familyCounts[rule.family] = {{"label", rule.label}, {"total", rows.size()}, {"perFrame", perFrame}, {"shown", shown}};
        for (std::size_t i = 0; i < shown; ++i) {
            const Row& row = *rows[i];
            const CodeNode& holder = graph.nodes[row.path.back()];
            InspectionEvidence e;
            e.id = newId<EvidenceTag>();
            e.area = rule.area;
            e.source = "game_code";
            e.moduleName = graph.files[holder.file];
            if (holder.file < input.relativePaths.size()) e.fileRelpath = input.relativePaths[holder.file];
            e.rva = holder.rva;
            e.peField = reachName(row.reach);
            e.strength = row.reach == 1 ? EvidenceStrength::Weak : EvidenceStrength::Strong;
            e.observed = row.observed;
            e.status = MetricStatus::Ok;
            e.ruleId = rule.ruleId();
            e.ruleVersion = rule.version;
            e.conclusion = conclusion(row);
            e.explanation = rule.meaning + (input.il2cpp ? kIl2cppLimit : "");
            out.evidence.push_back(std::move(e));
        }
    }
    out.counts = {{"classes", graph.classNames.size()},
                  {"functions", graph.nodes.size()},
                  {"perFrameFunctions", perFrameFunctions},
                  {"calls", graph.calls},
                  {"ambiguousCalls", graph.ambiguousCalls},
                  {"families", std::move(familyCounts)}};
    if (out.scrambled)
        out.notes.push_back("Names are scrambled in this build, so only counts are shown.");
    if (input.il2cpp) out.notes.push_back(std::string(kIl2cppLimit + 1));
    return out;
}

}  // namespace ludoris::inspection::gamecode
