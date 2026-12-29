#include "code_explain.h"

#include "../inspection/gamecode/code_findings.h"
#include "../inspection/gamecode/code_graph.h"

#include <algorithm>
#include <set>
#include <string_view>

namespace ludoris::application {
namespace {

using Words = std::vector<std::string>;

constexpr std::size_t kNameBytes = 60;
constexpr std::size_t kMaxContent = 3;   // then one sentence about what the reading cannot show

const char* const kHowOften = "These files show that this can happen, not how often.";

void add(Words& list, const std::string& value) {
    if (!value.empty() && std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
}

// A name from a game's files, made safe to read in a sentence.
std::string shortName(const std::string& text) {
    std::string out = inspection::gamecode::safeName(text);
    if (out.size() <= kNameBytes) return out;
    std::size_t cut = kNameBytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;   // not inside a character
    return out.substr(0, cut) + "\xE2\x80\xA6";
}

std::string joined(const Words& words) {
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i)
        out += (i == 0 ? "" : i + 1 == words.size() ? " and " : ", ") + words[i];
    return out;
}

// "A", "A and B", "A, B and 3 more"; "A, B and others" when the list itself was cut short.
std::string examples(const Words& names, bool cutShort = false) {
    Words shown(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(names.size(), 2)));
    if (cutShort) return joined({shown.size() == 2 ? shown[0] + ", " + shown[1] : joined(shown), "others"});
    if (names.size() > 2) return shown[0] + ", " + shown[1] + " and " + std::to_string(names.size() - 2) + " more";
    return joined(shown);
}

struct Family {
    const inspection::gamecode::CodeRule* rule = nullptr;
    Words everyFrame, namedLikeIt, calls;   // the functions the chains start at
    std::size_t rows = 0;
};

struct Group {
    Words can, names;
    bool cutShort = false;
    void take(const Family& family, const Words& from) {
        add(can, family.rule->can);
        for (const auto& name : from) add(names, name);
        cutShort = cutShort || family.rows >= inspection::gamecode::kRowsPerFamily;
    }
    bool empty() const { return can.empty(); }
};

Words fromGameCode(const AreaFacts& facts, const inspection::gamecode::CodeRules& rules) {
    std::vector<Family> families;
    for (const auto& rule : rules.rules()) {
        Family family;
        family.rule = &rule;
        for (const InspectionEvidence* e : facts.evidence) {
            if (e->source != "game_code" || e->ruleId != rule.ruleId()) continue;
            ++family.rows;
            std::string start = e->observed.substr(0, e->observed.find(" > "));
            start = start.substr(0, start.find(" ("));   // "(coroutine or async)" stays in the list below, not in a sentence
            const std::string entry = shortName(start);
            const std::string reach = e->peField.value_or("");
            add(reach == inspection::gamecode::kPerFrame        ? family.everyFrame
                : reach == inspection::gamecode::kPerFrameNamed ? family.namedLikeIt
                                                                : family.calls,
                entry);
        }
        if (family.rows) families.push_back(std::move(family));
    }

    Group first, more, named, elsewhere;
    bool sameCode = true;
    for (const auto& family : families) {
        if (!family.everyFrame.empty()) {
            if (first.empty()) {
                first.take(family, family.everyFrame);
                continue;
            }
            more.take(family, family.everyFrame);
            for (const auto& name : family.everyFrame)
                sameCode = sameCode && std::find(first.names.begin(), first.names.end(), name) != first.names.end();
        } else if (!family.namedLikeIt.empty()) {
            named.take(family, family.namedLikeIt);
        } else {
            elsewhere.take(family, family.calls);
        }
    }

    Words out;
    if (!first.empty())
        out.push_back("Code that runs every frame (" + examples(first.names, first.cutShort) + ") can " + joined(first.can) + ".");
    if (!more.empty())
        out.push_back((sameCode ? std::string("The same code can also ")
                                : "Code that runs every frame (" + examples(more.names, more.cutShort) + ") can also ") +
                      joined(more.can) + ".");
    if (!named.empty())
        out.push_back("Functions named like per-frame ones (" + examples(named.names, named.cutShort) + ") may " +
                      joined(named.can) + "; it is not confirmed that they run every frame.");
    if (!elsewhere.empty())
        out.push_back((out.empty() ? "The game\xE2\x80\x99s code can " : "Elsewhere, the code can ") + joined(elsewhere.can) +
                      " (" + examples(elsewhere.names, elsewhere.cutShort) + ").");
    return out;
}

Words fromCounts(const AreaFacts& facts, const inspection::gamecode::CodeRules& rules) {
    Words everyFrame, other;
    for (const auto& rule : rules.rules())
        for (const auto& count : facts.scrambled)
            if (count.family == rule.family && count.total > 0) add(count.perFrame > 0 ? everyFrame : other, rule.can);
    Words out;
    if (!everyFrame.empty()) out.push_back("Code that runs every frame can " + joined(everyFrame) + ".");
    if (!other.empty())
        out.push_back((out.empty() ? "The game\xE2\x80\x99s code can " : "Elsewhere, the code can ") + joined(other) + ".");
    if (!out.empty()) out.push_back("Names in this build are scrambled, so no function is named.");
    return out;
}

struct AreaWords {
    const char* area;
    const char* can;       // what the functions of this area let a program do
    const char* nothing;   // "Nothing Ludoris read points to ..."
};

const AreaWords& wordsFor(const std::string& area) {
    static const AreaWords list[] = {
        {"rendering", "draw with the graphics card", "a way of drawing with the graphics card"},
        {"memory", "ask Windows for memory", "the game asking for memory or freeing it"},
        {"streaming", "open and read files", "the game reading files"},
        {"threads", "start and manage threads, parts of the program that run side by side", "the game starting its own threads"},
        {"sync", "make threads wait for each other", "threads waiting for each other"},
        {"game_loop", "set how frames are paced", "a setting for how frames are paced"},
        {"engine", "", "a known game engine"},
        {"features", "", "an upscaling, frame generation or latency feature"},
        {"protection", "", "anti-cheat or protection software"},
    };
    for (const auto& words : list)
        if (area == words.area) return words;
    static const AreaWords other{"", "do this", "this"};
    return other;
}

std::string engineName(const std::string& ruleId, const std::string& label) {
    static const std::pair<const char*, const char*> engines[] = {
        {"engine.unity", "Unity"},         {"engine.unreal", "Unreal Engine"}, {"engine.source", "the Source engine"},
        {"engine.cryengine", "CryEngine"}, {"engine.godot", "Godot"},          {"engine.gamemaker", "GameMaker"},
    };
    const std::string id = ruleId.rfind("sig.", 0) == 0 ? ruleId.substr(4) : ruleId;
    for (const auto& [prefix, name] : engines)
        if (id.rfind(prefix, 0) == 0) return name;
    return label;
}

std::string withoutSuffix(std::string label) {
    for (const std::string_view suffix : {" libraries", " library"})
        if (label.size() > suffix.size() && label.compare(label.size() - suffix.size(), suffix.size(), suffix) == 0)
            return label.substr(0, label.size() - suffix.size());
    return label;
}

// Imports, files in the folder and Ghidra's results.
Words fromFiles(const AreaFacts& facts, const std::map<std::string, std::string>& labels) {
    const AreaWords& words = wordsFor(facts.area);
    const auto labelOf = [&labels](const InspectionEvidence& e) {
        const auto it = labels.find(e.ruleId);
        return it == labels.end() ? shortName(e.ruleId) : it->second;
    };

    Words strong, weak, called;
    bool archives = false, protector = false, encrypted = false, unpacked = false;
    for (const InspectionEvidence* e : facts.evidence) {
        if (e->source == "game_code") continue;
        if (e->source == "ghidra") {
            add(called, shortName(e->moduleName.value_or("")));
            continue;
        }
        if (e->ruleId == "io.archives") {
            archives = true;
            continue;
        }
        if (e->ruleId == "prot.code_encrypted") {
            encrypted = true;
            continue;
        }
        if (e->ruleId == "prot.code_unpacked_at_start") {
            unpacked = true;
            continue;
        }
        if (e->ruleId.rfind("prot.", 0) == 0) {
            protector = true;
            continue;
        }
        const std::string name = facts.area == "engine"     ? engineName(e->ruleId, labelOf(*e))
                                 : facts.area == "features" ? withoutSuffix(labelOf(*e))
                                                            : labelOf(*e);
        add(e->strength == EvidenceStrength::Strong ? strong : weak, name);
    }
    for (const auto& name : strong) weak.erase(std::remove(weak.begin(), weak.end(), name), weak.end());

    Words out;
    if (facts.area == "engine") {
        if (!strong.empty()) out.push_back("The game\xE2\x80\x99s files show that it uses " + joined(strong) + ".");
        if (!weak.empty())
            out.push_back((strong.empty() ? "The game\xE2\x80\x99s files suggest that it may use " : "Some files suggest it may also use ") +
                          joined(weak) + ".");
    } else if (facts.area == "features" || facts.area == "protection") {
        if (!strong.empty()) out.push_back("The game\xE2\x80\x99s files include " + joined(strong) + ".");
        if (!weak.empty())
            out.push_back((strong.empty() ? "The game\xE2\x80\x99s files may include " : "They may also include ") + joined(weak) + ".");
        if (protector) out.push_back("The program file has marks of a packer or protector.");
        if (encrypted)
            out.push_back("Part of the program\xE2\x80\x99s code is stored encrypted or compressed, so reading the file says "
                          "little about it, and Ludoris does not run deeper analysis on it.");
        if (unpacked) out.push_back("The game unpacks that code when it starts.");
        if (!out.empty())
            out.push_back(facts.area == "features" ? "Whether a feature is switched on depends on the game\xE2\x80\x99s settings."
                                                   : "Ludoris only reads files and never works around protection.");
    } else {
        if (!called.empty()) {
            out.push_back("The program\xE2\x80\x99s code calls Windows functions that can " + std::string(words.can) + " (" +
                          examples(called) + ").");
            out.push_back(kHowOften);
            return out;
        }
        Words names = strong;
        names.insert(names.end(), weak.begin(), weak.end());
        if (!names.empty()) {
            out.push_back(std::string(strong.empty() ? "The program may " : "The program can ") + words.can + " (" +
                          examples(names) + ").");
            out.push_back(facts.area == "rendering" ? "Which of these is used during play needs a recording."
                                                    : "This comes from the files, which cannot show what happens during play.");
        }
        if (archives) out.push_back("The game keeps data in packaged archive files.");
    }
    return out;
}

}  // namespace

std::vector<std::string> explainArea(const AreaFacts& facts, const inspection::gamecode::CodeRules& rules,
                                     const std::map<std::string, std::string>& labels) {
    Words out = facts.scrambled.empty() ? fromGameCode(facts, rules) : fromCounts(facts, rules);
    if (!out.empty()) {
        if (out.size() > kMaxContent) out.resize(kMaxContent);
        out.push_back(kHowOften);
        return out;
    }
    out = fromFiles(facts, labels);
    if (out.size() > kMaxContent + 1) out.resize(kMaxContent + 1);
    if (out.empty())
        out = {"Nothing Ludoris read points to " + std::string(wordsFor(facts.area).nothing) + ".",
               "This is not proof that it is absent."};
    return out;
}

}  // namespace ludoris::application
