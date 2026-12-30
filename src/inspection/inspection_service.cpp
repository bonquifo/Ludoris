#include "inspection_service.h"

#include "../platform/file_identity.h"
#include "../platform/qpc.h"
#include "../platform/sha256.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"
#include "../storage/maintenance.h"
#include "../storage/preferences.h"
#include "../storage/profile_service.h"
#include "../storage/repositories.h"
#include "byte_source.h"
#include "engine/engine_facts.h"
#include "gamecode/code_layout.h"
#include "pe_parser.h"
#include "protection/anti_cheat.h"
#include "steam_library.h"

#include <algorithm>
#include <map>
#include <set>

namespace ludoris::inspection {

using storage::Connection;
using storage::Statement;
using storage::Transaction;

namespace {

UtcMicros now() { return UtcMicros(utcNowMicros()); }

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const char* architectureName(PeMachine m) {
    switch (m) {
        case PeMachine::X64: return "x64";
        case PeMachine::X86: return "x86";
        case PeMachine::Arm64: return "arm64";
        case PeMachine::Other: return "other";
    }
    return "other";
}

// ---------------- persistence (inspections + inspection_evidence) ----------------
constexpr const char* kEvidenceCols =
    "id, inspection_id, subsystem, module_name, file_relpath, pe_field, file_offset, rva, source, strength, observed_value, "
    "status, rule_id, rule_version, conclusion, explanation";

Status insertEvidence(Connection& db, const InspectionId& inspection, const InspectionEvidence& e) {
    LUDORIS_TRY(st, db.prepare(std::string("INSERT INTO inspection_evidence(") + kEvidenceCols + ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);"));
    std::optional<std::int64_t> off = e.fileOffset ? std::optional<std::int64_t>(static_cast<std::int64_t>(*e.fileOffset)) : std::nullopt;
    std::optional<std::int64_t> rva = e.rva ? std::optional<std::int64_t>(*e.rva) : std::nullopt;
    st.value()
        .bind(1, e.id.toString())
        .bind(2, inspection.toString())
        .bind(3, std::string(toString(e.area)))
        .bind(4, e.moduleName)
        .bind(5, e.fileRelpath)
        .bind(6, e.peField)
        .bind(7, off)
        .bind(8, rva)
        .bind(9, e.source)
        .bind(10, std::string(toString(e.strength)))
        .bind(11, e.observed)
        .bind(12, std::string(toString(e.status)))
        .bind(13, e.ruleId)
        .bind(14, e.ruleVersion)
        .bind(15, e.conclusion)
        .bind(16, e.explanation);
    return st.value().run();
}

InspectionEvidence readEvidence(const Statement& s) {
    InspectionEvidence e;
    e.id = *EvidenceId::parse(s.text(0));
    e.area = parseEnum<EvidenceArea>(s.text(2)).value_or(EvidenceArea::Runtime);
    e.moduleName = s.optText(3);
    e.fileRelpath = s.optText(4);
    e.peField = s.optText(5);
    if (auto v = s.optI64(6)) e.fileOffset = static_cast<std::uint64_t>(*v);
    if (auto v = s.optI64(7)) e.rva = static_cast<std::uint32_t>(*v);
    e.source = s.text(8);
    e.strength = parseEnum<EvidenceStrength>(s.text(9)).value_or(EvidenceStrength::None);
    e.observed = s.optText(10).value_or("");
    e.status = parseEnum<MetricStatus>(s.text(11)).value_or(MetricStatus::Invalid);
    e.ruleId = s.text(12);
    e.ruleVersion = s.text(13);
    e.conclusion = s.text(14);
    e.explanation = s.text(15);
    return e;
}

Result<std::vector<InspectionEvidence>> loadEvidence(Connection& db, const InspectionId& id, const EvidenceFilter& filter) {
    std::string sql = std::string("SELECT ") + kEvidenceCols + " FROM inspection_evidence WHERE inspection_id = ?";
    if (filter.area) sql += " AND subsystem = ?";
    sql += " ORDER BY subsystem, rule_id, COALESCE(module_name,''), COALESCE(file_relpath,''), observed_value, id;";
    LUDORIS_TRY(st, db.prepare(sql));
    st.value().bind(1, id.toString());
    if (filter.area) st.value().bind(2, std::string(toString(*filter.area)));
    std::vector<InspectionEvidence> out;
    while (true) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back(readEvidence(st.value()));
    }
    return out;
}

Result<InspectionRecord> readRecord(const Statement& s) {
    InspectionRecord r;
    r.id = *InspectionId::parse(s.text(0));
    r.buildId = *BuildId::parse(s.text(1));
    r.startedUtc = UtcMicros(s.i64(2));
    if (auto v = s.optI64(3)) r.completedUtc = UtcMicros(*v);
    r.status = parseEnum<InspectionStatus>(s.text(4)).value_or(InspectionStatus::Failed);
    r.historical = s.i64(5) != 0;
    r.inspectorVersion = s.text(6);
    auto facts = nlohmann::json::parse(s.text(7), nullptr, false);
    if (facts.is_discarded() || !facts.is_object())
        return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "A stored inspection record is unreadable.", "capabilities_json is not a JSON object");
    r.facts = std::move(facts);
    r.rulesetVersion = r.facts.value("rulesetVersion", "");
    return r;
}
constexpr const char* kInspectionCols = "id, build_id, started_utc, completed_utc, status, historical, inspector_version, capabilities_json";

Result<std::optional<InspectionResult>> loadLatest(Connection& db, const GameId& game) {
    LUDORIS_TRY(st, db.prepare(std::string("SELECT ") + "i." + "id, i.build_id, i.started_utc, i.completed_utc, i.status, i.historical, "
                                   "i.inspector_version, i.capabilities_json FROM inspections i JOIN game_builds b ON b.id = i.build_id "
                                   "WHERE b.game_id = ? AND i.historical = 0 AND i.status <> 'running' "
                                   "ORDER BY i.started_utc DESC, i.id LIMIT 1;"));
    st.value().bind(1, game.toString());
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<InspectionResult>{};
    LUDORIS_TRY(rec, readRecord(st.value()));
    InspectionResult res;
    res.record = std::move(rec.value());
    res.record.gameId = game;
    LUDORIS_TRY(builds, storage::builds::forGame(db, game));
    for (const auto& b : builds.value())
        if (b.id == res.record.buildId) res.build = b;
    LUDORIS_TRY(ev, loadEvidence(db, res.record.id, {}));
    res.evidence = std::move(ev.value());
    return std::optional<InspectionResult>{std::move(res)};
}

InspectionEvidence makeEvidence(EvidenceArea area, const std::string& source, EvidenceStrength strength, std::string ruleId,
                                std::string observed, std::string conclusion, std::string explanation) {
    InspectionEvidence e;
    e.id = newId<EvidenceTag>();
    e.area = area;
    e.source = source;
    e.strength = strength;
    e.observed = std::move(observed);
    e.status = MetricStatus::Ok;
    e.ruleId = std::move(ruleId);
    e.ruleVersion = "1.0.0";
    e.conclusion = std::move(conclusion);
    e.explanation = std::move(explanation);
    return e;
}

const char* kIdentityConclusion = "Identifies this exact file only; it says nothing about performance.";

constexpr std::size_t kMaxSignatureModules = 64;
constexpr std::size_t kMaxRowsPerSignature = 8;
constexpr std::size_t kMaxSignatureRows = 400;

// The program, then the DLLs the folder scan listed (shallowest first), leaving out libraries made by others whose names
// would say nothing about the game.
std::vector<SignatureModule> signatureModules(const std::filesystem::path& exe, const std::string& exeName,
                                              const FolderScan* scan, const SignatureRuleSet& rules) {
    std::vector<SignatureModule> out{{exe, exeName}};
    if (!scan) return out;
    std::vector<const ScanEntry*> dlls;
    for (const auto& entry : scan->entries) {
        if (entry.isDirectory || !globMatch("*.dll", entry.relPath)) continue;
        const auto slash = entry.relPath.find_last_of('\\');
        const std::string name = slash == std::string::npos ? entry.relPath : entry.relPath.substr(slash + 1);
        bool skip = false;
        for (const auto& pattern : rules.skipModules) skip = skip || globMatch(pattern, name);
        if (!skip) dlls.push_back(&entry);
    }
    std::stable_sort(dlls.begin(), dlls.end(), [](const ScanEntry* a, const ScanEntry* b) {
        return std::count(a->relPath.begin(), a->relPath.end(), '\\') < std::count(b->relPath.begin(), b->relPath.end(), '\\');
    });
    for (const ScanEntry* entry : dlls) {
        if (out.size() >= kMaxSignatureModules) break;
        const auto slash = entry->relPath.find_last_of('\\');
        out.push_back({exe.parent_path() / pathFromUtf8(entry->relPath),
                       slash == std::string::npos ? entry->relPath : entry->relPath.substr(slash + 1)});
    }
    return out;
}

void addSignatureEvidence(const SignatureScanResult& scan, const SignatureRuleSet& rules, std::vector<InspectionEvidence>& out) {
    std::map<std::string, const SignatureRule*> byId;
    for (const auto& r : rules.rules) byId[r.ruleId] = &r;
    std::map<std::string, std::size_t> perRule;
    std::size_t rows = 0;
    for (const auto& hit : scan.hits) {
        const auto rule = byId.find(hit.ruleId);
        if (rule == byId.end() || rows >= kMaxSignatureRows || perRule[hit.ruleId]++ >= kMaxRowsPerSignature) continue;
        auto e = makeEvidence(rule->second->area, "signature", EvidenceStrength::Weak, hit.ruleId,
                              std::to_string(hit.count) + (hit.count == 1 ? " match" : " matches") + " in " + hit.module + " " + hit.section,
                              rules.conclusion, rule->second->label + ": exact bytes found; the surrounding text is not kept.");
        e.moduleName = hit.module;
        e.peField = hit.section;
        out.push_back(std::move(e));
        ++rows;
    }
}

// Code stored encrypted or compressed, per module, and whether the program unpacks it when it starts.
void addProtectionEvidence(const SignatureScanResult& scan, const std::string& exeName, nlohmann::json& facts,
                           std::vector<InspectionEvidence>& out) {
    bool stored = false, unpacked = false;
    nlohmann::json sections = nlohmann::json::array();
    for (const auto& s : scan.entropy) {
        if (s.module == exeName)
            sections.push_back({{"section", s.section}, {"chunks", s.chunks}, {"randomChunks", s.randomChunks}});
        if (!s.encrypted()) continue;
        const std::string observed = "section " + s.section + " of " + s.module + ": " + std::to_string(s.randomChunks) + " of " +
                                     std::to_string(s.chunks) + " pieces of 64 KiB look random";
        auto e = makeEvidence(EvidenceArea::Protection, "entropy", EvidenceStrength::Strong, "prot.code_encrypted", observed,
                              "This code is stored encrypted or compressed, so it cannot be read from the file.",
                              "Ordinary program code repeats itself; encrypted or compressed bytes do not.");
        e.moduleName = s.module;
        e.peField = s.section;
        out.push_back(std::move(e));
        if (s.module != exeName) continue;
        stored = true;
        if (s.importedLibraries <= 2 && !unpacked) {
            unpacked = true;
            auto u = makeEvidence(EvidenceArea::Protection, "entropy", EvidenceStrength::Strong, "prot.code_unpacked_at_start",
                                  "the program imports " + std::to_string(s.importedLibraries) +
                                      (s.importedLibraries == 1 ? " library" : " libraries"),
                                  "The code is unpacked when the game starts.",
                                  "A program that imports almost nothing usually loads the rest itself.");
            u.moduleName = s.module;
            out.push_back(std::move(u));
        }
    }
    facts = {{"codeStoredEncrypted", stored}, {"unpackedAtStart", unpacked}, {"sections", std::move(sections)}};
}

void addUnityVersion(const std::filesystem::path& folder, const FolderScan* scan, std::vector<InspectionEvidence>& out) {
    if (!scan) return;
    for (const auto& entry : scan->entries) {
        if (entry.isDirectory || !globMatch("UnityPlayer.dll", entry.relPath)) continue;
        const auto info = readVersionInfo(folder / pathFromUtf8(entry.relPath));
        if (!info || !info.value().hasVersionResource) return;
        const auto version = info.value().productVersion ? info.value().productVersion : info.value().fixedFileVersion;
        if (!version) return;
        auto e = makeEvidence(EvidenceArea::Engine, "version_info", EvidenceStrength::Strong, "engine.unity.version",
                              "Unity " + *version, "The version of the Unity player that ships with the game.",
                              "Read from the version resource of UnityPlayer.dll.");
        e.moduleName = "UnityPlayer.dll";
        e.fileRelpath = entry.relPath;
        out.push_back(std::move(e));
        return;
    }
}

// What the game's own files say about how a Unity or Unreal game was built.
void addEngineFacts(const std::filesystem::path& exe, std::stop_token stop, nlohmann::json& facts, std::vector<InspectionEvidence>& out) {
    const engine::EngineFacts found = engine::readEngineFacts(exe, stop);
    if (found.engine.empty()) return;
    facts = {{"engine", found.engine}, {"company", found.company}, {"product", found.product}, {"project", found.project}};
    for (const auto& fact : found.facts) {
        auto e = makeEvidence(EvidenceArea::Engine, "engine_files", fact.observed ? EvidenceStrength::Strong : EvidenceStrength::Weak,
                              "engine." + found.engine + "." + fact.id, fact.value, fact.sentence, "Read from " + fact.how + ".");
        e.peField = fact.area;
        out.push_back(std::move(e));
    }
}

}  // namespace

void to_json(nlohmann::json& j, const InspectionRecord& r) {
    j = nlohmann::json{{"id", r.id},
                       {"buildId", r.buildId},
                       {"gameId", r.gameId},
                       {"status", r.status},
                       {"historical", r.historical},
                       {"startedUtc", r.startedUtc},
                       {"completedUtc", r.completedUtc ? nlohmann::json(*r.completedUtc) : nlohmann::json(nullptr)},
                       {"inspectorVersion", r.inspectorVersion},
                       {"rulesetVersion", r.rulesetVersion},
                       {"facts", r.facts}};
}

void to_json(nlohmann::json& j, const InspectionResult& r) {
    j = nlohmann::json{{"inspection", r.record}, {"build", r.build}, {"evidence", r.evidence}};
}

nlohmann::json InspectionService::summarize(const std::vector<InspectionEvidence>& evidence) {
    nlohmann::json s = nlohmann::json::object();

    // Per-area rule hits (deduplicated by rule), strongest first.
    std::map<std::string, std::map<std::string, nlohmann::json>> byArea;
    std::map<std::string, std::map<std::string, int>> counts;
    for (const auto& e : evidence) {
        const std::string area(toString(e.area));
        if (e.area == EvidenceArea::FileIdentity || e.area == EvidenceArea::Signing) continue;
        counts[area][e.ruleId]++;
        auto& slot = byArea[area][e.ruleId];
        if (slot.is_null()) slot = {{"ruleId", e.ruleId}, {"strength", e.strength}, {"conclusion", e.conclusion}};
        else if (e.strength == EvidenceStrength::Strong) slot["strength"] = e.strength;
    }
    nlohmann::json areas = nlohmann::json::object();
    for (auto& [area, rules] : byArea) {
        nlohmann::json list = nlohmann::json::array();
        for (auto& [id, v] : rules) {
            v["evidenceCount"] = counts[area][id];
            list.push_back(v);
        }
        std::stable_sort(list.begin(), list.end(), [](const nlohmann::json& a, const nlohmann::json& b) {
            const bool sa = a["strength"] == "strong", sb = b["strength"] == "strong";
            return sa != sb ? sa : a["ruleId"].get<std::string>() < b["ruleId"].get<std::string>();
        });
        areas[area] = std::move(list);
    }
    s["areas"] = std::move(areas);

    // Engine: never guess. 0 candidates -> unknown, 1 -> likely, >1 -> ambiguous candidate list.
    std::map<std::string, EvidenceStrength> families;
    for (const auto& e : evidence) {
        if (e.area != EvidenceArea::Engine) continue;
        const std::string id = e.ruleId.rfind("sig.", 0) == 0 ? e.ruleId.substr(4) : e.ruleId;
        const auto p1 = id.find('.');
        const auto p2 = p1 == std::string::npos ? p1 : id.find('.', p1 + 1);
        const std::string fam = p1 == std::string::npos ? id : id.substr(p1 + 1, p2 == std::string::npos ? std::string::npos : p2 - p1 - 1);
        auto it = families.find(fam);
        if (it == families.end()) families[fam] = e.strength;
        else if (e.strength == EvidenceStrength::Strong) it->second = EvidenceStrength::Strong;
    }
    nlohmann::json engine;
    if (families.empty()) {
        engine = {{"status", "unknown"}, {"candidates", nlohmann::json::array()},
                  {"note", "No engine evidence was found. This is not evidence that the game has no engine."}};
    } else {
        nlohmann::json cands = nlohmann::json::array();
        for (const auto& [fam, str] : families) cands.push_back({{"family", fam}, {"strength", str}});
        std::stable_sort(cands.begin(), cands.end(), [](const nlohmann::json& a, const nlohmann::json& b) {
            const bool sa = a["strength"] == "strong", sb = b["strength"] == "strong";
            return sa != sb ? sa : a["family"].get<std::string>() < b["family"].get<std::string>();
        });
        engine = {{"status", families.size() == 1 ? "likely" : "ambiguous"}, {"candidates", std::move(cands)},
                  {"note", "Engine hints are clues from file and import names, not proof."}};
    }
    s["engine"] = std::move(engine);

    auto flag = [&](EvidenceArea a) {
        for (const auto& e : evidence)
            if (e.area == a) return true;
        return false;
    };
    s["hasAntiCheatEvidence"] = flag(EvidenceArea::AntiCheat);
    s["hasProtectionEvidence"] = flag(EvidenceArea::Protection);
    s["hasEncryptedCode"] = std::any_of(evidence.begin(), evidence.end(),
                                        [](const InspectionEvidence& e) { return e.ruleId == "prot.code_encrypted"; });
    s["hasUpscalerEvidence"] = flag(EvidenceArea::Upscaler);
    s["hasFrameGenerationEvidence"] = flag(EvidenceArea::FrameGeneration);
    s["limits"] = "Static evidence describes what a build contains or links against. It cannot show what limits performance; only a capture can.";
    return s;
}

Result<std::optional<InspectionResult>> InspectionService::latest(const GameId& game) {
    auto g = store_.lock();
    return loadLatest(g.db(), game);
}

Result<std::vector<InspectionEvidence>> InspectionService::evidence(const InspectionId& id, const EvidenceFilter& filter) {
    auto g = store_.lock();
    return loadEvidence(g.db(), id, filter);
}

Result<InspectionResult> InspectionService::inspect(const GameId& gameId, const InspectOptions& options, std::stop_token stop) {
    if (options.deep && !options.confirmAuthorized)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Inspection, "Deep analysis needs an explicit confirmation that you are authorized to analyze this build.",
                         "deep requested without confirmAuthorized", false, "Add --confirm-authorized, or run without --deep.");
    if (options.deep && !deep_)
        return makeError(ErrorCode::Unsupported, Subsystem::Inspection, "Deep analysis is not available on this machine.",
                         "no deep analyzer registered", false, "Run the standard inspection, or install the optional analysis tooling.");

    // --- resolve the game and the file to inspect (never a launch) ---
    storage::GameRow game;
    bool pauseDuringPlay = true;
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, storage::games::get(g.db(), gameId));
        game = std::move(row.value());
    }
    {
        storage::PreferenceService prefs(store_);
        auto p = prefs.get("background.pause_analysis_during_play");
        if (p && p.value().value.is_boolean()) pauseDuringPlay = p.value().value.get<bool>();
    }
    if (pauseDuringPlay) {
        storage::MaintenanceService maint(store_);
        LUDORIS_TRY(active, maint.captureActive());
        if (active.value())
            return makeError(ErrorCode::Deferred, Subsystem::Inspection, "A capture is in progress, so inspection was deferred.",
                             "inspection deferred while a capture is active", false, "Run it again after the capture ends.");
    }

    std::filesystem::path exePath;
    if (options.pathOverride) exePath = *options.pathOverride;
    else if (game.profile.selectedPath) exePath = pathFromUtf8(*game.profile.selectedPath);
    else
        return makeError(ErrorCode::InvalidArgument, Subsystem::Inspection, "This game's file location was not saved, so pass the executable path to inspect.",
                         "no saved path and no override", false, "Use --path <executable>.");

    LUDORIS_TRY(before, queryFileIdentity(exePath));
    LUDORIS_TRY(canon, canonicalPath(exePath));
    const std::filesystem::path exe = canon.value();
    const std::string exeName = pathToUtf8(exe.filename());

    InspectionResult result;
    result.record.id = newId<InspectionTag>();
    result.record.gameId = gameId;
    result.record.startedUtc = now();
    result.record.inspectorVersion = kInspectorVersion;
    result.record.rulesetVersion = embeddedRuleSet().rulesetVersion;
    nlohmann::json facts = nlohmann::json::object();
    std::vector<std::string> notes;
    bool partial = false;

    // --- file facts ---
    nlohmann::json fileFacts = {{"fileName", exeName},
                                {"sizeBytes", before.value().size},
                                {"modifiedUtc", filetimeToUnixMicros(before.value().lastWriteFiletime)}};
    std::optional<std::string> sha;
    if (options.hash) {
        std::function<void(std::uint64_t)> prog;
        if (options.onHashProgress) {
            const auto total = static_cast<std::uint64_t>(before.value().size);
            prog = [&options, total](std::uint64_t done) { options.onHashProgress(done, total); };
        }
        auto h = sha256FileHex(exe, stop, prog);
        if (!h) return h.error();
        sha = h.value();
        fileFacts["sha256"] = *sha;
    } else {
        fileFacts["sha256"] = nullptr;
        fileFacts["sha256Status"] = "not_collected";
        notes.push_back("The file was not hashed (--no-hash), so builds are matched by size and modified time only.");
    }
    if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Inspection was canceled.");

    // --- PE structure ---
    std::optional<PeInfo> pe;
    std::optional<Error> peError;
    std::optional<std::uint64_t> functionCount;
    {
        auto reader = BoundedFileReader::open(exe);
        if (!reader) return reader.error();
        auto parsed = parsePe(*reader.value());
        if (parsed) pe = std::move(parsed.value());
        else peError = parsed.error();
        if (pe && pe->machine == PeMachine::X64 && pe->exceptionSize) {
            if (auto ranges = readFunctionRanges(*reader.value(), *pe)) {
                std::set<std::uint32_t> starts;
                for (const auto& r : ranges.value()) starts.insert(r.function);
                functionCount = static_cast<std::uint64_t>(starts.size());
            }
        }
    }
    nlohmann::json peFacts = nlohmann::json::object();
    if (pe) {
        peFacts = {{"machine", machineName(pe->machine)},
                   {"is64Bit", pe->is64Bit},
                   {"isDll", pe->isDll},
                   {"subsystem", pe->subsystem},
                   {"timeDateStamp", pe->timeDateStamp},
                   {"timeDateStampNote", "Not guaranteed to be a build date."},
                   {"sectionCount", pe->sections.size()},
                   {"importedModules", pe->imports.size()},
                   {"delayImportedModules", pe->delayImports.size()},
                   {"importedFunctions", pe->totalImportedFunctions()},
                   {"hasExports", pe->hasExports},
                   {"hasTls", pe->hasTls},
                   {"hasDebugDirectory", pe->hasDebugDirectory},
                   {"isManaged", pe->isManaged},
                   {"overlayBytes", pe->overlaySize}};
        if (functionCount) peFacts["functionCount"] = *functionCount;
        for (const auto& n : pe->notes) notes.push_back(n);
        if (!pe->notes.empty()) partial = true;
    } else {
        peFacts = {{"status", "unreadable"}, {"errorCode", toString(peError->code)}, {"reason", peError->userMessage}};
        notes.push_back("The executable's PE structure could not be read: " + peError->userMessage);
    }

    // --- version resource and signature ---
    VersionInfo vi;
    nlohmann::json versionFacts = {{"status", "none"}};
    if (auto v = readVersionInfo(exe)) {
        vi = v.value();
        if (vi.hasVersionResource)
            versionFacts = {{"status", "ok"},
                            {"fileVersion", detail::optionalJson(vi.fileVersion)},
                            {"productVersion", detail::optionalJson(vi.productVersion)},
                            {"productName", detail::optionalJson(vi.productName)},
                            {"companyName", detail::optionalJson(vi.companyName)},
                            {"originalFilename", detail::optionalJson(vi.originalFilename)}};
    } else {
        versionFacts = {{"status", "invalid"}, {"reason", v.error().userMessage}};
        partial = true;
    }
    const SigningInfo signing = verifySigning(exe);
    nlohmann::json signingFacts = {{"status", signing.status}, {"publisher", detail::optionalJson(signing.publisher)}};

    // --- folder scan ---
    std::optional<FolderScan> scan;
    if (options.folderScan) {
        auto sc = scanInstallFolder(exe.parent_path(), options.folderLimits, stop);
        if (sc) {
            scan = std::move(sc.value());
            if (scan->canceled) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Inspection was canceled.");
            if (scan->truncated || scan->timedOut) {
                partial = true;
                notes.push_back(scan->timedOut ? "The folder scan hit its time budget, so folder-based evidence is incomplete."
                                               : "The folder scan hit its entry limit, so folder-based evidence is incomplete.");
            }
        } else {
            partial = true;
            notes.push_back("The install folder could not be scanned: " + sc.error().userMessage);
        }
    }

    // --- evidence ---
    std::vector<InspectionEvidence> evidence;
    {
        EvaluationInput in;
        in.pe = pe ? &*pe : nullptr;
        in.exeFileName = exeName;
        in.exeRelPath = exeName;
        in.scan = scan ? &scan->entries : nullptr;
        evidence = evaluateRules(embeddedRuleSet(), in);
    }
    if (sha) {
        auto e = makeEvidence(EvidenceArea::FileIdentity, "file_hash", EvidenceStrength::Strong, "identity.sha256", "SHA-256 " + *sha,
                              kIdentityConclusion, "Streaming SHA-256 of the selected executable.");
        e.moduleName = exeName;
        evidence.push_back(std::move(e));
    }
    if (vi.hasVersionResource && vi.fileVersion) {
        auto e = makeEvidence(EvidenceArea::FileIdentity, "version_info", EvidenceStrength::Strong, "identity.file_version",
                              "FileVersion " + *vi.fileVersion, kIdentityConclusion, "Read from the executable's version resource.");
        e.moduleName = exeName;
        evidence.push_back(std::move(e));
    }
    {
        auto e = makeEvidence(EvidenceArea::Signing, "authenticode", EvidenceStrength::Strong, "signing.authenticode",
                              std::string("Authenticode: ") + std::string(toString(signing.status)) + (signing.publisher ? " (" + *signing.publisher + ")" : ""),
                              "A valid signature shows who signed the file; it does not describe performance.",
                              signing.status == SigningStatus::Unsigned
                                  ? "No embedded signature was found. Windows system files are often catalog-signed instead, which is not checked here."
                                  : "Embedded signature checked locally; no network or revocation lookup.");
        if (signing.status == SigningStatus::Unknown) e.status = MetricStatus::Unsupported;
        e.moduleName = exeName;
        evidence.push_back(std::move(e));
    }

    addUnityVersion(exe.parent_path(), scan ? &*scan : nullptr, evidence);
    nlohmann::json engineFacts = nullptr;
    if (options.folderScan) addEngineFacts(exe, stop, engineFacts, evidence);
    if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Inspection was canceled.");
    if (auto steam = steamGameFor(exe)) {
        std::error_code ec;
        if (std::filesystem::is_directory(steam->shaderCacheFolder, ec)) {
            auto e = makeEvidence(EvidenceArea::Runtime, "steam_library", EvidenceStrength::Strong, "files.steam_shader_cache",
                                  "Steam keeps a shader cache for this game", "Steam stores compiled shaders for this game.",
                                  "Found next to the Steam library the game is installed in.");
            evidence.push_back(std::move(e));
        }
    }

    // --- names in the program files, and whether its code is stored encrypted ---
    nlohmann::json protectionFacts = nullptr;
    nlohmann::json signatureFacts = {{"status", "not_collected"}};
    bool codeEncrypted = false;
    if (options.signatures && pe) {
        const SignatureRuleSet& rules = embeddedSignatureRules();
        const auto modules = signatureModules(exe, exeName, scan ? &*scan : nullptr, rules);
        const SignatureScanResult found = scanSignatures(modules, rules, options.signatureLimits, stop);
        if (found.canceled) return makeError(ErrorCode::Canceled, Subsystem::Inspection, "Inspection was canceled.");
        addSignatureEvidence(found, rules, evidence);
        addProtectionEvidence(found, exeName, protectionFacts, evidence);
        codeEncrypted = protectionFacts.value("codeStoredEncrypted", false);
        signatureFacts = {{"status", "ok"},
                          {"rulesetVersion", rules.rulesetVersion},
                          {"modulesScanned", found.modulesScanned},
                          {"modulesSkipped", found.modulesSkipped},
                          {"bytesRead", found.bytesRead},
                          {"typeNames", found.typeNames},
                          {"byteLimitReached", found.byteLimitReached},
                          {"timedOut", found.timedOut}};
        if (found.timedOut || found.byteLimitReached) {
            partial = true;
            notes.push_back("The search for names in the program files stopped at its " +
                            std::string(found.timedOut ? "time" : "size") + " limit, so it is incomplete.");
        }
    }

    // --- optional deep analysis, only after every refusal rule ---
    nlohmann::json deepFacts = nullptr;
    if (options.deep) {
        const bool protectedBuild = pe && !pe->protectorMarkers.empty();
        if (!pe) {
            deepFacts = {{"status", "refused"}, {"reason", "The executable could not be parsed as a PE file."}};
            partial = true;
        } else if (protectedBuild) {
            deepFacts = {{"status", "refused"}, {"reason", "The build shows packer/protector markers; deep analysis is not attempted on protected builds."}};
            partial = true;
        } else if (codeEncrypted && gamecode::detectCodeLayout(exe).kind == gamecode::CodeKind::Native) {
            deepFacts = {{"status", "refused"},
                         {"reason", "The program\xE2\x80\x99s code is stored encrypted or compressed, so reading the file would find "
                                    "almost nothing. Ludoris does not analyze it."}};
            partial = true;
        } else if (!sha) {
            deepFacts = {{"status", "refused"}, {"reason", "Deep analysis requires the build hash (do not pass --no-hash)."}};
            partial = true;
        } else {
            auto d = deep_->analyze(exe, *sha, stop);
            if (d) {
                deepFacts = d.value().details;
                deepFacts["status"] = d.value().analysisIncomplete ? "incomplete" : "ok";
                deepFacts["evidenceRows"] = d.value().evidence.size();
                deepFacts["notes"] = d.value().notes;
                if (d.value().analysisIncomplete) {
                    partial = true;
                    notes.push_back("Deep analysis did not finish; its evidence is a lower bound.");
                }
                for (auto& e : d.value().evidence) evidence.push_back(std::move(e));
            } else if (d.error().code == ErrorCode::Canceled) {
                return d.error();
            } else {
                deepFacts = {{"status", "failed"}, {"errorCode", toString(d.error().code)}, {"reason", d.error().userMessage}, {"detail", d.error().technicalDetail.substr(0, 1800)}};
                partial = true;
            }
        }
    }

    // --- the file must not have changed under us ---
    if (auto after = queryFileIdentity(exe)) {
        if (after.value().size != before.value().size || after.value().lastWriteFiletime != before.value().lastWriteFiletime) {
            partial = true;
            notes.push_back("The file changed while it was being inspected; results may mix two versions.");
        }
    }

    facts["file"] = std::move(fileFacts);
    facts["pe"] = std::move(peFacts);
    facts["version"] = std::move(versionFacts);
    facts["signing"] = std::move(signingFacts);
    facts["folder"] = scan ? nlohmann::json(*scan) : nlohmann::json{{"status", "not_collected"}};
    facts["deep"] = std::move(deepFacts);
    facts["signatures"] = std::move(signatureFacts);
    facts["protection"] = std::move(protectionFacts);
    facts["engine"] = std::move(engineFacts);
    facts["rulesetVersion"] = embeddedRuleSet().rulesetVersion;
    facts["notes"] = notes;
    facts["summary"] = summarize(evidence);

    result.record.status = (!pe) ? InspectionStatus::Failed : (partial ? InspectionStatus::Partial : InspectionStatus::Completed);
    result.record.completedUtc = now();
    result.record.facts = std::move(facts);
    result.evidence = std::move(evidence);

    // --- persist: reuse the matching build, else create one; older inspections become historical ---
    GameBuild build;
    build.gameId = gameId;
    build.sha256 = sha;
    build.fileSize = ByteCount(before.value().size);
    build.modifiedUtc = UtcMicros(filetimeToUnixMicros(before.value().lastWriteFiletime));
    build.fileVersion = vi.fileVersion ? vi.fileVersion : vi.fixedFileVersion;
    if (pe) build.architecture = std::string(architectureName(pe->machine));
    if (game.profile.rememberPath) build.inspectedPath = pathToUtf8(exe);

    {
        auto g = store_.lock();
        Connection& db = g.db();
        LUDORIS_TRY(tx, Transaction::begin(db));
        LUDORIS_TRY(existing, storage::builds::forGame(db, gameId));
        std::optional<GameBuild> match;
        for (const auto& b : existing.value()) {
            const bool same = sha ? (b.sha256 && *b.sha256 == *sha)
                                  : (!b.sha256 && b.fileSize.value == build.fileSize.value && b.modifiedUtc.value == build.modifiedUtc.value);
            if (same) { match = b; break; }
        }
        if (match) {
            build = *match;
            if (!build.fileVersion && (vi.fileVersion || vi.fixedFileVersion)) build.fileVersion = vi.fileVersion ? vi.fileVersion : vi.fixedFileVersion;
            build.inspectionRevision += 1;
            // This is the build on disk now: it becomes the latest one, with the file time it has now.
            build.modifiedUtc = UtcMicros(filetimeToUnixMicros(before.value().lastWriteFiletime));
            LUDORIS_TRY(current, db.prepare("UPDATE game_builds SET inspection_revision = inspection_revision + 1, modified_utc = ?, "
                                            "created_utc = ? WHERE id = ?;"));
            current.value().bind(1, build.modifiedUtc.value).bind(2, result.record.startedUtc.value).bind(3, build.id.toString());
            LUDORIS_CHECK(current.value().run());
        } else {
            build.id = newId<BuildTag>();
            build.inspectionRevision = 1;
            LUDORIS_CHECK(storage::builds::insert(db, build, result.record.startedUtc));
        }
        result.record.buildId = build.id;
        result.build = build;

        {
            LUDORIS_TRY(hist, db.prepare("UPDATE inspections SET historical = 1 WHERE historical = 0 AND build_id IN "
                                         "(SELECT id FROM game_builds WHERE game_id = ?);"));
            hist.value().bind(1, gameId.toString());
            LUDORIS_CHECK(hist.value().run());
        }
        {
            LUDORIS_TRY(ins, db.prepare("INSERT INTO inspections(id, build_id, started_utc, completed_utc, status, historical, inspector_version, "
                                        "capabilities_json) VALUES(?,?,?,?,?,0,?,?);"));
            ins.value()
                .bind(1, result.record.id.toString())
                .bind(2, build.id.toString())
                .bind(3, result.record.startedUtc.value)
                .bind(4, result.record.completedUtc->value)
                .bind(5, std::string(toString(result.record.status)))
                .bind(6, result.record.inspectorVersion)
                .bind(7, result.record.facts.dump());
            LUDORIS_CHECK(ins.value().run());
        }
        for (const auto& e : result.evidence) LUDORIS_CHECK(insertEvidence(db, result.record.id, e));
        std::vector<std::string> antiCheat;
        for (const auto& e : result.evidence) {
            if (e.area != EvidenceArea::AntiCheat) continue;
            if (const auto* known = embeddedAntiCheatCatalog().byRuleId(e.ruleId))
                if (std::find(antiCheat.begin(), antiCheat.end(), known->id) == antiCheat.end()) antiCheat.push_back(known->id);
        }
        LUDORIS_CHECK(storage::protection::replaceSource(db, gameId, "install_folder", antiCheat, result.record.startedUtc));
        LUDORIS_CHECK(tx.value().commit());
    }
    // An update or reinstall puts a different file at the saved path. The player asked for that path to be inspected, so
    // the profile follows it; until then capture refuses it as changed.
    if (!options.pathOverride && pe && game.profile.selectedFileId && *game.profile.selectedFileId != before.value().idString()) {
        storage::ProfileService profiles(store_);
        LUDORIS_TRY(moved, profiles.relocate(gameId, exe, false, stop));
        (void)moved;
    }
    return result;   // a non-PE file is recorded as status=failed; facts explain why
}

}  // namespace ludoris::inspection
