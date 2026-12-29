#include "game_profile.h"

#include "../inspection/gamecode/code_findings.h"
#include "../inspection/gamecode/code_rules.h"
#include "../inspection/inspection_service.h"
#include "../inspection/rules.h"
#include "../inspection/signatures/signature_scan.h"
#include "code_explain.h"
#include "format.h"

#include <algorithm>
#include <map>
#include <set>

namespace ludoris::application {

const char* certaintyText(Certainty certainty) {
    switch (certainty) {
        case Certainty::Detected: return "Detected";
        case Certainty::Possible: return "Possible";
        case Certainty::Unknown: return "Unknown";
    }
    return "Unknown";
}

namespace {

struct Area {
    const char* key;
    const char* icon;
    const char* title;
    std::vector<EvidenceArea> areas;
    const char* noneFound;
    const char* cannotShow;
};

const std::vector<Area>& areas() {
    static const std::vector<Area> list{
        {"rendering", "layers", "Rendering", {EvidenceArea::GraphicsApi}, "No graphics API reference found",
         "Which API is used during play, and how hard it drives the graphics card, needs a recording."},
        {"memory", "ram", "Memory allocation", {EvidenceArea::MemoryApi}, "No memory API reference found",
         "Imports alone cannot reveal a custom pool, an allocation rate or a leak."},
        {"streaming", "folder", "Asset streaming", {EvidenceArea::FileIoApi}, "No file I/O reference found",
         "Read sizes, latency and streaming stalls are not visible in the files."},
        {"threads", "chip", "Thread scheduling", {EvidenceArea::ThreadApi}, "Worker roles unresolved",
         "How many threads run, and where they wait, needs a trace."},
        {"sync", "trace", "Synchronization", {EvidenceArea::SyncApi}, "No wait operation reference found",
         "Contention and time spent waiting need a trace."},
        {"game_loop", "clock", "Game loop and frame pacing", {EvidenceArea::GameLoop}, "No frame pacing setting found",
         "How long each frame takes, and how evenly frames arrive, needs a recording."},
        {"engine", "pc", "Engine", {EvidenceArea::Engine}, "No engine evidence found",
         "Finding no engine marker is not evidence that the game has none."},
        {"features", "scan", "Upscaling and latency",
         {EvidenceArea::Upscaler, EvidenceArea::FrameGeneration, EvidenceArea::LowLatency},
         "No upscaling or latency library found",
         "Whether a feature is switched on depends on the game\xE2\x80\x99s settings."},
        {"protection", "shield", "Anti-cheat and protection", {EvidenceArea::AntiCheat, EvidenceArea::Protection},
         "No anti-cheat or protector marker found",
         "Ludoris never works around protection. If it blocks a recording, that is reported as unavailable."},
    };
    return list;
}

}  // namespace

std::map<std::string, std::string> ruleLabels() {
    std::map<std::string, std::string> labels;
    for (const auto& rule : inspection::embeddedRuleSet().rules) labels[rule.ruleId] = rule.label;
    // Ghidra's results are stored under one rule per category (deep_export.cpp).
    labels["deep.api_refs.allocator"] = "Memory functions called in code";
    labels["deep.api_refs.graphics"] = "Graphics start-up in code";
    labels["deep.api_refs.file_io"] = "File functions called in code";
    labels["deep.api_refs.thread"] = "Thread functions called in code";
    labels["deep.api_refs.sync"] = "Wait functions called in code";
    for (const auto& rule : inspection::gamecode::CodeRules::embedded().rules()) labels[rule.ruleId()] = rule.label;
    for (const auto& rule : inspection::embeddedSignatureRules().rules) labels[rule.ruleId] = rule.label;
    labels["prot.code_encrypted"] = "Code stored encrypted or compressed";
    labels["prot.code_unpacked_at_start"] = "Code unpacked when the game starts";
    labels["engine.unity.version"] = "Unity version";
    labels["files.steam_shader_cache"] = "Steam shader cache";
    return labels;
}

namespace {

// "VirtualAlloc: 4 functions" from a stored Ghidra row ("4 function(s) reference VirtualAlloc (9 reference(s))...").
std::string ghidraItem(const InspectionEvidence& e) {
    const std::string api = e.moduleName.value_or(std::string("function"));
    const auto digits = e.observed.find_first_not_of("0123456789");
    if (digits == 0 || digits == std::string::npos || e.observed.compare(digits, 12, " function(s)") != 0) return api;
    const std::string count = e.observed.substr(0, digits);
    return api + ": " + count + (count == "1" ? " function" : " functions");
}

std::string join(const std::vector<std::string>& values, const char* separator) {
    std::string out;
    for (const auto& value : values) out += (out.empty() ? "" : separator) + value;
    return out;
}

// The per-family counts of a build whose names are scrambled, for one area; empty otherwise.
std::vector<CodeCount> scrambledCounts(const nlohmann::json& deep, const Area& area) {
    std::vector<CodeCount> out;
    if (!deep.is_object() || !deep.value("scrambled", false)) return out;
    const auto counts = deep.find("counts");
    if (counts == deep.end() || !counts->is_object()) return out;
    const auto families = counts->find("families");
    if (families == counts->end() || !families->is_object()) return out;
    for (const auto& rule : inspection::gamecode::CodeRules::embedded().rules()) {
        const auto family = families->find(rule.family);
        if (family == families->end() || !family->is_object()) continue;
        if (std::find(area.areas.begin(), area.areas.end(), rule.area) == area.areas.end()) continue;
        out.push_back({rule.family, family->value("total", 0), family->value("perFrame", 0)});
    }
    return out;
}

// Per-frame chains first, then those only named like them, then the rest.
int reachOrder(const InspectionEvidence& e) {
    const std::string reach = e.peField.value_or("");
    return reach == inspection::gamecode::kPerFrame ? 0 : reach == inspection::gamecode::kPerFrameNamed ? 1 : 2;
}

// How much of the game's own code the last deeper analysis read.
std::string coverageText(const nlohmann::json& deep) {
    if (!deep.is_object()) return {};
    const std::string status = deep.value("status", std::string());
    if (status == "failed" || status == "refused") return "Deeper analysis did not finish. " + deep.value("reason", std::string());
    const std::string kind = deep.value("kind", std::string());
    if (kind != "unity_mono" && kind != "unity_il2cpp" && kind != "dotnet") return {};
    const auto counts = deep.find("counts");
    if (counts == deep.end() || !counts->contains("families"))
        return "Game code: only the number of classes and functions could be read.";
    std::string out;
    if (kind == "unity_il2cpp") {
        out = "Game code: a Unity IL2CPP build. Calls the compiler merged into their caller, or made through pointers, are "
              "not visible.";
    } else {
        const auto files = deep.find("codeFiles");
        if (files == deep.end()) return {};
        const auto read = files->value("read", 0), total = files->value("total", 0);
        out = "Game code: " + std::to_string(read) + " of " + std::to_string(total) + (total == 1 ? " code file" : " code files") +
              " read.";
    }
    if (deep.value("scrambled", false)) out += " Names are scrambled, so only counts are shown.";
    return out;
}

CodeArea makeCodeArea(const Area& area, const std::vector<InspectionEvidence>& evidence,
                        const std::map<std::string, std::string>& labels, const nlohmann::json& deep) {
    constexpr std::size_t kMaxItems = 60;
    CodeArea s;
    s.key = area.key;
    s.icon = area.icon;
    s.title = area.title;
    s.cannotShow = area.cannotShow;

    std::vector<std::string> strong, weak;
    std::map<std::string, std::set<std::string>> groups;
    std::set<std::string> conclusions;
    bool ghidra = false;
    AreaFacts facts;
    facts.area = area.key;
    facts.scrambled = scrambledCounts(deep, area);
    std::vector<const InspectionEvidence*> code;
    for (const auto& e : evidence) {
        if (std::find(area.areas.begin(), area.areas.end(), e.area) == area.areas.end()) continue;
        facts.evidence.push_back(&e);
        const auto label = labels.find(e.ruleId);
        const std::string name = label == labels.end() ? e.ruleId : label->second;
        auto& list = e.strength == EvidenceStrength::Strong ? strong : weak;
        if (std::find(list.begin(), list.end(), name) == list.end()) list.push_back(name);
        // One sentence for all of an area's Ghidra rows (below), not one per function.
        if (e.source == "ghidra") ghidra = true;
        else if (e.source != "game_code") conclusions.insert(e.conclusion);
        if (e.source == "ghidra") {
            groups["Program code (Ghidra)"].insert(ghidraItem(e));
        } else if (e.source == "game_code") {
            code.push_back(&e);
        } else if (e.source == "pe_import" || e.source == "pe_delay_import") {
            const auto bang = e.observed.find('!');
            groups[e.moduleName.value_or("Imports")].insert(
                bang == std::string::npos ? std::string("imported library") : e.observed.substr(bang + 1));
        } else if (e.source == "signature") {
            groups["Names in " + e.moduleName.value_or("the program")].insert(name);
        } else if (e.source == "entropy") {
            groups["Program code"].insert(e.observed);
        } else if (e.source == "file_scan") {
            groups["Files in the game folder"].insert(e.fileRelpath.value_or(e.observed));
        } else {
            groups["Program header"].insert(e.observed);
        }
    }

    for (const auto& count : facts.scrambled) {
        if (count.total <= 0) continue;
        const auto label = labels.find("code." + count.family);
        if (label != labels.end()) strong.push_back(label->second);
    }

    s.certainty = !strong.empty() ? Certainty::Detected : !weak.empty() ? Certainty::Possible : Certainty::Unknown;
    std::vector<std::string> named = strong;
    for (const auto& name : weak)
        if (std::find(named.begin(), named.end(), name) == named.end()) named.push_back(name);
    if (named.size() > 2) {
        const auto more = named.size() - 2;
        named.resize(2);
        s.summary = join(named, ", ") + " and " + std::to_string(more) + " more";
    } else {
        s.summary = named.empty() ? std::string(area.noneFound) : join(named, ", ");
    }
    std::size_t items = 0;
    std::stable_sort(code.begin(), code.end(), [](const InspectionEvidence* a, const InspectionEvidence* b) {
        return reachOrder(*a) != reachOrder(*b) ? reachOrder(*a) < reachOrder(*b) : a->observed < b->observed;
    });
    ReferenceGroup gameCode{"Game code", {}};
    for (const InspectionEvidence* e : code)
        if (items < kMaxItems && std::find(gameCode.items.begin(), gameCode.items.end(), e->observed) == gameCode.items.end()) {
            gameCode.items.push_back(e->observed);
            ++items;
        }
    for (const auto& count : facts.scrambled) {
        const auto label = labels.find("code." + count.family);
        if (count.total > 0 && label != labels.end())
            gameCode.items.push_back(label->second + ": " + std::to_string(count.total) +
                                     (count.total == 1 ? " place" : " places"));
    }
    if (!gameCode.items.empty()) s.references.push_back(std::move(gameCode));
    for (auto& [module, names] : groups) {
        ReferenceGroup group;
        group.module = module;
        for (const auto& item : names) {
            if (items >= kMaxItems) break;
            group.items.push_back(item);
            ++items;
        }
        if (!group.items.empty()) s.references.push_back(std::move(group));
    }
    if (ghidra)
        conclusions.insert("The program\xE2\x80\x99s code calls these functions; that does not show how often, or whether that code "
                           "matters while playing.");
    if (!code.empty() || !facts.scrambled.empty())
        conclusions.insert("Game code facts come from reading the game\xE2\x80\x99s own code, which shows what can run.");
    s.conclusions.assign(conclusions.begin(), conclusions.end());
    for (const auto& sentence : explainArea(facts, inspection::gamecode::CodeRules::embedded(), labels))
        s.explanation += (s.explanation.empty() ? "" : " ") + sentence;
    return s;
}

const CodeArea& byKey(const std::vector<CodeArea>& subsystems, const char* key) {
    return *std::find_if(subsystems.begin(), subsystems.end(), [key](const CodeArea& s) { return s.key == key; });
}

std::string architectureText(const nlohmann::json& pe) {
    const std::string machine = pe.value("machine", std::string());
    if (machine == "x64") return "64-bit" + std::string(kDot) + "x86-64";
    if (machine == "x86") return "32-bit" + std::string(kDot) + "x86";
    if (machine == "arm64") return "64-bit" + std::string(kDot) + "ARM64";
    return "Other architecture";
}

std::vector<ProfileRow> makeRows(const inspection::InspectionResult& result, const std::vector<CodeArea>& subsystems) {
    const auto& facts = result.record.facts;
    const auto object = [&facts](const char* key) {
        const auto it = facts.find(key);
        return it != facts.end() && it->is_object() ? *it : nlohmann::json::object();
    };
    const auto pe = object("pe");
    const auto folder = object("folder");
    const bool failed = result.record.status == InspectionStatus::Failed;

    std::vector<ProfileRow> rows;
    std::string program = failed ? std::string("Could not be read as a Windows executable") : architectureText(pe);
    if (object("signing").value("status", std::string()) == "signed_valid") program += std::string(kDot) + "signed";
    if (!failed && pe.value("functionCount", std::int64_t{0}) > 0)
        program += std::string(kDot) + "about " + number(static_cast<double>(pe.value("functionCount", std::int64_t{0})), 0) + " functions";
    rows.push_back({"file", "Windows executable", program, failed ? Certainty::Unknown : Certainty::Detected});

    const auto& rendering = byKey(subsystems, "rendering");
    rows.push_back({"layers", "Graphics API", rendering.summary, rendering.certainty});

    const auto& engine = byKey(subsystems, "engine");
    rows.push_back({"pc", "Engine", engine.summary, engine.certainty});

    ProfileRow archives{"folder", "Asset archives", "The install folder was not scanned", Certainty::Unknown};
    if (folder.contains("archives") && folder.at("archives").is_object()) {
        const auto count = folder.at("archives").value("count", std::int64_t{0});
        const auto size = folder.at("archives").value("bytes", std::int64_t{0});
        archives.detail = count == 0 ? "No archive files found in the selected folder"
                                     : number(static_cast<double>(count), 0) + (count == 1 ? " archive file" : " archive files") +
                                           " (" + bytes(size) + ") in the selected folder";
        if (count > 0) archives.certainty = Certainty::Detected;
    }
    rows.push_back(archives);

    // Features the player should know about are listed only when the files mention them.
    for (const char* key : {"features", "protection"}) {
        const auto& s = byKey(subsystems, key);
        if (s.certainty != Certainty::Unknown) rows.push_back({s.icon, s.title, s.summary, s.certainty});
    }

    rows.push_back({"chip", "CPU scheduling", "Worker distribution requires a trace", Certainty::Unknown});
    const auto memoryFrom = [&result](bool gameCode) {
        return std::any_of(result.evidence.begin(), result.evidence.end(), [gameCode](const InspectionEvidence& e) {
            return e.area == EvidenceArea::MemoryApi && (e.source == "game_code") == gameCode;
        });
    };
    rows.push_back({"ram", "Memory management",
                    memoryFrom(true)    ? "Game code creates or frees memory; how often requires a trace"
                    : memoryFrom(false) ? "Memory APIs imported; allocator behavior requires a trace"
                                        : "Allocator behavior requires a trace",
                    Certainty::Unknown});
    return rows;
}

}  // namespace

Result<GameProfileView> loadGameProfile(storage::Store& store, const GameId& game, const Now& now) {
    GameProfileView view;
    LUDORIS_TRY(card, loadCard(store, game, now));
    view.game = std::move(card.value());

    inspection::InspectionService service(store);
    LUDORIS_TRY(latest, service.latest(game));
    if (!latest.value()) return view;
    const auto& result = *latest.value();
    view.inspected = true;
    view.failed = result.record.status == InspectionStatus::Failed;
    view.partial = result.record.status == InspectionStatus::Partial;
    view.inspectedWhen = day(result.record.completedUtc.value_or(result.record.startedUtc), now.utc, now.offsetMinutes);
    if (const auto notes = result.record.facts.find("notes"); notes != result.record.facts.end() && notes->is_array())
        for (const auto& note : *notes)
            if (note.is_string()) view.notes.push_back(note.get<std::string>());

    const auto labels = ruleLabels();
    const auto deep = result.record.facts.find("deep");
    const nlohmann::json deepFacts = deep == result.record.facts.end() ? nlohmann::json() : *deep;
    for (const auto& area : areas()) view.subsystems.push_back(makeCodeArea(area, result.evidence, labels, deepFacts));
    view.codeCoverage = coverageText(deepFacts);
    view.rows = makeRows(result, view.subsystems);

    // The highest Direct3D version or Vulkan first: DXGI alone says little.
    std::vector<std::pair<int, const InspectionEvidence*>> graphics;
    for (const auto& e : result.evidence) {
        if (e.area != EvidenceArea::GraphicsApi) continue;
        const std::string id = e.ruleId.rfind("sig.", 0) == 0 ? e.ruleId.substr(4) : e.ruleId;
        const int rank = id == "gfx.d3d12" || id == "gfx.d3d12.agility" ? 0
                         : id == "gfx.vulkan"                            ? 1
                         : id == "gfx.d3d11"                             ? 2
                         : id == "gfx.dxgi"                              ? 5
                                                                         : 3;
        graphics.emplace_back(rank + (e.strength == EvidenceStrength::Strong ? 0 : 10), &e);
    }
    std::stable_sort(graphics.begin(), graphics.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (!graphics.empty()) {
        const auto label = labels.find(graphics.front().second->ruleId);
        view.graphicsTitle = label == labels.end() ? graphics.front().second->ruleId : label->second;
        for (const auto& [rank, e] : graphics) {
            // A Ghidra row's moduleName is a function, not a library.
            const std::string module = e->source == "ghidra" ? std::string() : e->moduleName.value_or(std::string());
            if (!module.empty() &&
                std::find(view.graphicsModules.begin(), view.graphicsModules.end(), module) == view.graphicsModules.end())
                view.graphicsModules.push_back(module);
        }
    }
    return view;
}

}  // namespace ludoris::application
