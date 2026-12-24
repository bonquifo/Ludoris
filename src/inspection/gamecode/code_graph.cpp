#include "code_graph.h"

#include "code_layout.h"

#include <algorithm>
#include <map>
#include <set>

namespace ludoris::inspection::gamecode {

namespace {

constexpr std::size_t kMaxNameCharacters = 160;
constexpr const char* kDeferredNote = " (coroutine or async)";

// "List`1" -> "List"; "Outer`1+Inner`2<int>" -> "Outer+Inner".
std::string withoutGenerics(std::string_view s) {
    std::string out;
    int depth = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '`') {
            while (i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9') ++i;
        } else if (c == '<' && i != 0 && s[i - 1] != '.' && s[i - 1] != '+' && s[i - 1] != '/') {
            ++depth;
        } else if (c == '>' && depth > 0) {
            --depth;
        } else if (depth == 0) {
            out.push_back(c);
        }
    }
    return out;
}

std::string lastPart(std::string_view type) {
    const auto dot = type.find_last_of('.');
    return std::string(dot == std::string_view::npos ? type : type.substr(dot + 1));
}

std::string label(std::string_view type, std::string_view name, bool deferred) {
    return safeName(lastPart(withoutGenerics(type))) + "." + safeName(name) + (deferred ? kDeferredNote : "");
}

// The function that caused compiler-made code: "<Load>d__0" and "<Load>b__1_0" -> "Load".
std::optional<std::string> causedBy(std::string_view name) {
    if (name.empty() || name.front() != '<') return std::nullopt;
    const auto close = name.find('>');
    if (close == std::string_view::npos) return std::nullopt;
    const auto open = name.rfind('<', close);
    if (close <= open + 1) return std::nullopt;
    return std::string(name.substr(open + 1, close - open - 1));
}

bool compilerMade(std::string_view typeName) { return !typeName.empty() && typeName.front() == '<'; }

std::uint32_t rowOf(const nlohmann::json& entry, const char* key) {
    const auto it = entry.find(key);
    if (it == entry.end() || !it->is_string()) return 0;
    const std::string& s = it->get_ref<const std::string&>();
    if (s.size() < 3) return 0;
    return static_cast<std::uint32_t>(std::strtoul(s.c_str(), nullptr, 16) & 0x00FFFFFF);
}

std::string text(const nlohmann::json& entry, const char* key) {
    const auto it = entry.find(key);
    return it != entry.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::int64_t number(const nlohmann::json& entry, const char* key, std::int64_t fallback) {
    const auto it = entry.find(key);
    return it != entry.end() && it->is_number_integer() ? it->get<std::int64_t>() : fallback;
}

void addOnce(std::vector<std::uint32_t>& list, std::uint32_t value) {
    if (std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
}

void addOnce(std::vector<ExternalCall>& list, ExternalCall value) {
    for (const auto& e : list)
        if (e.target == value.target) return;
    list.push_back(std::move(value));
}

}  // namespace

std::string safeName(std::string_view raw) {
    std::string out;
    std::size_t characters = 0;
    for (std::size_t i = 0; i < raw.size() && characters < kMaxNameCharacters;) {
        const auto lead = static_cast<unsigned char>(raw[i]);
        const std::size_t length = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : 4;
        if (i + length > raw.size()) break;
        std::uint32_t code = length == 1 ? lead : lead & (0x7F >> length);
        for (std::size_t k = 1; k < length; ++k) code = (code << 6) | (static_cast<unsigned char>(raw[i + k]) & 0x3F);
        const bool control = code < 0x20 || (code >= 0x7F && code <= 0x9F);
        const bool direction = code == 0x061C || code == 0x200E || code == 0x200F || (code >= 0x2028 && code <= 0x202E) ||
                               (code >= 0x2066 && code <= 0x2069);
        if (!control && !direction) {
            out.append(raw.substr(i, length));
            ++characters;
        }
        i += length;
    }
    return out;
}

ExternalCall externalCall(std::string_view fullName) {
    ExternalCall out;
    out.target = withoutGenerics(fullName);
    std::string_view rest = out.target;
    if (rest.size() > 6 && rest.substr(rest.size() - 6) == "..ctor") {
        out.shown = "new " + safeName(lastPart(rest.substr(0, rest.size() - 6)));
        return out;
    }
    const auto method = rest.find_last_of('.');
    if (method == std::string_view::npos) {
        out.shown = safeName(rest);
        return out;
    }
    out.shown = safeName(lastPart(rest.substr(0, method))) + "." + safeName(rest.substr(method + 1));
    return out;
}

// ---------------- managed assemblies ----------------

void ManagedGraphBuilder::beginFile(std::string assembly) {
    file_ = {};
    file_.name = std::move(assembly);
}

void ManagedGraphBuilder::discardFile() { file_ = {}; }

void ManagedGraphBuilder::add(std::string_view section, const nlohmann::json& entry) {
    if (section == "types") {
        Type t;
        t.printed = text(entry, "full_name");
        t.name = text(entry, "name");
        t.enclosing = rowOf(entry, "enclosing_type_token");
        if (const auto list = entry.find("method_list"); list != entry.end() && list->is_object()) {
            t.firstMethod = static_cast<std::uint32_t>(number(*list, "first_row", 0));
            t.methodCount = static_cast<std::uint32_t>(number(*list, "count", 0));
        }
        if (const std::uint32_t row = rowOf(entry, "token")) file_.types.emplace(row, std::move(t));
    } else if (section == "call_edges") {
        const std::string opcode = text(entry, "opcode");
        if (opcode != "call" && opcode != "callvirt" && opcode != "newobj") return;   // taking a pointer is not calling
        Call c;
        c.caller = rowOf(entry, "caller_token");
        c.callerName = text(entry, "caller");
        c.targetName = text(entry, "target_name");
        c.targetType = text(entry, "target_declaring_type");
        if (text(entry, "target_kind") == "method-def") c.target = rowOf(entry, "target_token");
        if (c.caller && !c.targetName.empty()) file_.calls.push_back(std::move(c));
    } else if (section == "methods") {
        const auto signature = entry.find("signature");
        if (signature == entry.end() || !signature->is_object()) return;
        const auto parameters = signature->find("parameter_types");
        if (parameters == signature->end() || !parameters->is_array()) return;
        for (const auto& p : *parameters)
            if (p.is_string() && p.get_ref<const std::string&>().find("Microsoft.Xna.Framework.GameTime") != std::string::npos) {
                file_.gameTime.push_back(rowOf(entry, "token"));
                break;
            }
    }
}

void ManagedGraphBuilder::endFile() {
    const auto index = static_cast<std::uint32_t>(graph_.files.size());
    graph_.files.push_back(file_.name);
    resolve(index);
    file_ = {};
}

void ManagedGraphBuilder::resolve(std::uint32_t fileIndex) {
    auto& types = file_.types;
    // Full names with the outer classes of nested ones, which the printed name leaves out.
    const auto compose = [&](std::uint32_t row) {
        std::vector<const Type*> chain;
        for (auto it = types.find(row); it != types.end() && chain.size() < 16; it = types.find(it->second.enclosing))
            chain.push_back(&it->second);
        std::string out;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) out += out.empty() ? (*it)->printed : "." + (*it)->name;
        return out;
    };
    std::map<std::uint32_t, std::uint32_t> byFirstMethod;   // first method row -> type row
    for (auto& [row, t] : types) {
        t.composed = compose(row);
        if (t.methodCount) byFirstMethod[t.firstMethod] = row;
        if (compilerMade(t.name)) continue;
        graph_.classNames.push_back(t.name);
        gameTypes_.insert(withoutGenerics(t.composed));
        gameTypes_.insert(withoutGenerics(t.printed));
    }
    const auto typeOfMethod = [&](std::uint32_t method) -> std::uint32_t {
        auto it = byFirstMethod.upper_bound(method);
        if (it == byFirstMethod.begin()) return 0;
        --it;
        const Type& t = types.at(it->second);
        return method < t.firstMethod + t.methodCount ? it->second : 0;
    };

    // Where a method of this assembly belongs: the class and function it is credited to.
    struct Home {
        std::uint32_t type = 0;
        std::string name;
        bool deferred = false, merged = false;
    };
    const auto homeOf = [&](std::uint32_t method, const std::string& name) -> std::optional<Home> {
        std::uint32_t row = typeOfMethod(method);
        if (!row) return std::nullopt;
        const Type* t = &types.at(row);
        Home home{row, name};
        const bool madeType = compilerMade(t->name);
        if (madeType) {
            if (t->name.rfind("<PrivateImplementationDetails>", 0) == 0) return std::nullopt;
            if (name == ".ctor" || name == ".cctor") return std::nullopt;
            const bool lambdas = t->name.rfind("<>c", 0) == 0;
            if (!lambdas) {   // a state machine, "<Load>d__0"
                const auto cause = causedBy(t->name);
                if (!cause) return std::nullopt;
                home.name = *cause;
                home.deferred = true;
            }
            while (compilerMade(t->name)) {
                const auto outer = types.find(t->enclosing);
                if (outer == types.end()) return std::nullopt;
                row = outer->first;
                t = &outer->second;
            }
            home.type = row;
            home.merged = true;
        }
        if (!home.deferred) {
            if (const auto cause = causedBy(home.name)) {
                home.name = *cause;
                home.merged = true;
            }
        }
        return home;
    };

    std::unordered_map<std::uint32_t, std::uint32_t> byRow;   // method row -> node
    std::map<std::tuple<std::uint32_t, std::string, bool>, std::uint32_t> byFunction;   // (type row, name, deferred)
    const auto newNode = [&](const Home& home) {
        const auto id = static_cast<std::uint32_t>(graph_.nodes.size());
        CodeNode n;
        n.file = fileIndex;
        n.type = types.at(home.type).composed;
        n.name = home.name;
        n.deferred = home.deferred;
        n.label = label(n.type, n.name, n.deferred);
        graph_.nodes.push_back(std::move(n));
        byName_[withoutGenerics(types.at(home.type).composed) + "\n" + home.name].push_back(id);
        const std::string printed = withoutGenerics(types.at(home.type).printed);
        if (printed != withoutGenerics(types.at(home.type).composed)) byName_[printed + "\n" + home.name].push_back(id);
        return id;
    };

    // Every method named by a call, ordinary ones first so that compiler-made code can join them.
    std::map<std::uint32_t, std::string> names;
    for (const auto& c : file_.calls) {
        const std::uint32_t type = typeOfMethod(c.caller);
        if (type) {
            const std::string prefix = types.at(type).printed + ".";
            names.emplace(c.caller, c.callerName.rfind(prefix, 0) == 0 ? c.callerName.substr(prefix.size()) : c.callerName);
        }
        if (c.target) names.emplace(c.target, c.targetName);
    }
    std::vector<std::pair<std::uint32_t, Home>> merged;
    for (const auto& [row, name] : names) {
        const auto home = homeOf(row, name);
        if (!home) continue;
        if (home->merged) {
            merged.emplace_back(row, *home);
            continue;
        }
        const std::uint32_t id = newNode(*home);
        byRow[row] = id;
        byFunction.emplace(std::make_tuple(home->type, home->name, false), id);
    }
    for (const auto& [row, home] : merged) {
        const auto key = std::make_tuple(home.type, home.name, home.deferred);
        auto it = byFunction.find(key);
        if (it == byFunction.end()) it = byFunction.emplace(key, newNode(home)).first;
        byRow[row] = it->second;
    }
    for (const std::uint32_t row : file_.gameTime)
        if (const auto it = byRow.find(row); it != byRow.end()) graph_.nodes[it->second].takesGameTime = true;

    for (const auto& c : file_.calls) {
        const auto from = byRow.find(c.caller);
        if (from == byRow.end()) continue;
        ++graph_.calls;
        if (c.target) {
            const auto to = byRow.find(c.target);
            if (to != byRow.end() && to->second != from->second) addOnce(graph_.nodes[from->second].calls, to->second);
            continue;
        }
        const std::string type = withoutGenerics(c.targetType);
        if (!type.empty()) pending_.push_back({from->second, type, c.targetName});
    }
}

CodeGraph ManagedGraphBuilder::finish() {
    // Only now is it known which names are the game's: a call into another assembly of the game joins by full name.
    for (const auto& p : pending_) {
        if (!gameTypes_.count(p.type)) {
            addOnce(graph_.nodes[p.from].externals, externalCall(p.type + "." + p.name));
            continue;
        }
        const auto it = byName_.find(p.type + "\n" + p.name);
        if (it == byName_.end()) continue;
        for (const std::uint32_t to : it->second)
            if (to != p.from && !graph_.nodes[to].deferred) addOnce(graph_.nodes[p.from].calls, to);
    }
    pending_.clear();
    return std::move(graph_);
}

// ---------------- IL2CPP ----------------

void Il2cppProgram::add(std::string_view section, const nlohmann::json& entry) {
    const auto index = [&](const char* key) {
        const std::int64_t v = number(entry, key, -1);
        return v >= 0 && v <= UINT32_MAX ? static_cast<std::uint32_t>(v) : UINT32_MAX;
    };
    if (section == "images") {
        images.push_back({text(entry, "name"), index("type_start"), index("type_count")});
    } else if (section == "types") {
        types.push_back({text(entry, "name"), text(entry, "namespace"), number(entry, "declaring_type", -1)});
    } else if (section == "methods") {
        methods.push_back({text(entry, "name"), index("declaring_type"), std::nullopt});
    } else if (section == "method_addresses") {
        const std::size_t i = addresses++;
        if (i >= methods.size() || text(entry, "state") != "code") return;
        const std::string rva = text(entry, "rva");
        const unsigned long long v = rva.empty() ? 0 : std::strtoull(rva.c_str(), nullptr, 16);
        if (v != 0 && v <= UINT32_MAX) methods[i].rva = static_cast<std::uint32_t>(v);
    }
}

std::vector<bool> Il2cppProgram::gameTypes() const {
    std::vector<bool> game(types.size(), false);
    for (const auto& image : images) {
        if (isFrameworkAssembly(image.name)) continue;
        const std::uint64_t end = std::min<std::uint64_t>(static_cast<std::uint64_t>(image.typeStart) + image.typeCount, types.size());
        for (std::uint64_t i = image.typeStart; i < end; ++i) game[i] = true;
    }
    return game;
}

std::vector<std::uint32_t> Il2cppProgram::gameFunctionStarts() const {
    const auto game = gameTypes();
    std::set<std::uint32_t> out;
    for (const auto& m : methods)
        if (m.rva && m.type < game.size() && game[m.type]) out.insert(*m.rva);
    return {out.begin(), out.end()};
}

std::unordered_set<std::uint32_t> Il2cppProgram::functionStarts() const {
    std::unordered_set<std::uint32_t> out;
    for (const auto& m : methods)
        if (m.rva) out.insert(*m.rva);
    return out;
}

CodeGraph buildIl2cppGraph(const Il2cppProgram& program, const CodeRules& rules, const CallMap& calls) {
    CodeGraph graph;
    graph.files.push_back("GameAssembly.dll");
    const auto game = program.gameTypes();

    const auto composed = [&](std::uint32_t type) {
        std::vector<std::uint32_t> chain;
        for (std::int64_t t = type; t >= 0 && t < static_cast<std::int64_t>(program.types.size()) && chain.size() < 16;
             t = program.types[static_cast<std::size_t>(t)].enclosing)
            chain.push_back(static_cast<std::uint32_t>(t));
        std::string out;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const auto& t = program.types[*it];
            if (!out.empty()) out += ".";
            if (!t.space.empty()) out += t.space + ".";
            out += t.name;
        }
        return out;
    };
    for (std::size_t i = 0; i < program.types.size(); ++i)
        if (game[i] && !compilerMade(program.types[i].name)) graph.classNames.push_back(program.types[i].name);

    // One node for each function of the game, with compiler-made code joined to the function that caused it.
    std::vector<std::uint32_t> nodeOf(program.methods.size(), UINT32_MAX);
    std::map<std::tuple<std::uint32_t, std::string, bool>, std::uint32_t> byFunction;
    const auto place = [&](std::size_t i, bool mergedPass) {
        const auto& m = program.methods[i];
        if (m.type >= game.size() || !game[m.type]) return;
        std::uint32_t type = m.type;
        std::string name = m.name;
        bool deferred = false, merged = false;
        const std::string& typeName = program.types[type].name;
        if (compilerMade(typeName)) {
            if (typeName.rfind("<PrivateImplementationDetails>", 0) == 0 || name == ".ctor" || name == ".cctor") return;
            if (typeName.rfind("<>c", 0) != 0) {
                const auto cause = causedBy(typeName);
                if (!cause) return;
                name = *cause;
                deferred = true;
            }
            for (int up = 0; up < 16 && compilerMade(program.types[type].name); ++up) {
                const std::int64_t outer = program.types[type].enclosing;
                if (outer < 0 || outer >= static_cast<std::int64_t>(program.types.size())) return;
                type = static_cast<std::uint32_t>(outer);
            }
            merged = true;
        }
        if (!deferred) {
            if (const auto cause = causedBy(name)) {
                name = *cause;
                merged = true;
            }
        }
        if (merged != mergedPass) return;
        const auto key = std::make_tuple(type, name, deferred);
        if (merged) {
            if (const auto it = byFunction.find(key); it != byFunction.end()) {
                nodeOf[i] = it->second;
                return;
            }
        }
        const auto id = static_cast<std::uint32_t>(graph.nodes.size());
        CodeNode n;
        n.type = composed(type);
        n.name = name;
        n.deferred = deferred;
        n.label = label(n.type, name, deferred);
        n.rva = m.rva;
        graph.nodes.push_back(std::move(n));
        byFunction.emplace(key, id);
        nodeOf[i] = id;
    };
    for (const bool mergedPass : {false, true})
        for (std::size_t i = 0; i < program.methods.size(); ++i) place(i, mergedPass);

    std::unordered_map<std::uint32_t, std::vector<std::size_t>> at;   // address -> methods there
    for (std::size_t i = 0; i < program.methods.size(); ++i)
        if (program.methods[i].rva) at[*program.methods[i].rva].push_back(i);

    // What a call to an address means, worked out once per address.
    struct Meaning {
        std::optional<std::uint32_t> node;
        std::optional<ExternalCall> external;
        bool ambiguous = false;
    };
    const auto fullName = [&](std::size_t i) {
        const auto& m = program.methods[i];
        return externalCall(composed(m.type) + "." + m.name);
    };
    const auto meaningOf = [&](const std::vector<std::size_t>& here) {
        Meaning out;
        if (here.size() == 1) {
            const std::size_t i = here.front();
            if (nodeOf[i] != UINT32_MAX)
                out.node = nodeOf[i];
            else
                out.external = fullName(i);
            return out;
        }
        const CodeRule* shared = nullptr;
        bool allSameRule = true, anyMeaning = false, constructorFamily = true, monoBehaviour = false;
        std::vector<std::string> shown, targets;
        for (const std::size_t i : here) {
            const ExternalCall e = fullName(i);
            const CodeRule* rule = rules.match(e.target);
            if (rule || nodeOf[i] != UINT32_MAX) anyMeaning = true;
            if (targets.empty())
                shared = rule;
            else if (rule != shared)
                allSameRule = false;
            targets.push_back(e.target);
            if (std::find(shown.begin(), shown.end(), e.shown) == shown.end()) shown.push_back(e.shown);
            if (e.target == "UnityEngine.MonoBehaviour..ctor")
                monoBehaviour = true;
            else if (e.target != "UnityEngine.Behaviour..ctor" && e.target != "UnityEngine.Component..ctor")
                constructorFamily = false;
        }
        if (shared && allSameRule) {
            std::string joined = shown.front();
            for (std::size_t k = 1; k < shown.size() && k < 3; ++k) joined += " or " + shown[k];
            out.external = ExternalCall{targets.front(), joined};
        } else if (constructorFamily && monoBehaviour) {   // Unity merges these three constructors into one
            out.external = externalCall("UnityEngine.MonoBehaviour..ctor");
        } else {
            out.ambiguous = anyMeaning;
        }
        return out;
    };

    std::unordered_map<std::uint32_t, Meaning> meanings;
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const std::uint32_t from = nodeOf[i];
        if (from == UINT32_MAX || !program.methods[i].rva) continue;
        const auto found = calls.find(*program.methods[i].rva);
        if (found == calls.end()) continue;
        for (const std::uint32_t target : found->second) {
            const auto there = at.find(target);
            if (there == at.end()) continue;
            auto it = meanings.find(target);
            if (it == meanings.end()) it = meanings.emplace(target, meaningOf(there->second)).first;
            const Meaning& m = it->second;
            ++graph.calls;
            if (m.ambiguous) ++graph.ambiguousCalls;
            if (m.node && *m.node != from) addOnce(graph.nodes[from].calls, *m.node);
            if (m.external) addOnce(graph.nodes[from].externals, *m.external);
        }
    }
    return graph;
}

}  // namespace ludoris::inspection::gamecode
