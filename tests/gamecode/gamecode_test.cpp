// The game code reader on small hand-written inputs.
#include "../../src/inspection/gamecode/code_findings.h"
#include "../../src/inspection/gamecode/game_code_analyzer.h"
#include "../../src/inspection/gamecode/il2cpp_calls.h"
#include "../support/pe_builder.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <cstring>

namespace ludoris::inspection::gamecode {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using ludoris::testing::TempDir;
using ludoris::testing::writeFile;
using ludoris::testing::writeText;

std::string token(const char* table, std::uint32_t row) {
    char out[16];
    std::snprintf(out, sizeof(out), "0x%s%06x", table, row);
    return out;
}

// ---------------- names and rules ----------------

TEST(CodeNames, LosesControlAndDirectionCharactersAndIsCutShort) {
    EXPECT_EQ(safeName("A\x01" "B\x7F" "C\xE2\x80\xAE" "D\xE2\x81\xA6" "E\xD8\x9C" "F\n"), "ABCDEF");
    EXPECT_EQ(safeName("Gegner\xC3\xBC\xE6\x95\xB5"), "Gegner\xC3\xBC\xE6\x95\xB5") << "ordinary letters of any script stay";
    EXPECT_EQ(safeName(std::string(500, 'x')).size(), 160u);
    EXPECT_EQ(safeName("cut\xE6\x95"), "cut") << "a broken last character is dropped";
}

TEST(CodeNames, WritesCallsTheWayAPlayerCanReadThem) {
    EXPECT_EQ(externalCall("UnityEngine.GameObject..ctor").shown, "new GameObject");
    EXPECT_EQ(externalCall("System.GC.Collect").shown, "GC.Collect");
    const auto pooled = externalCall("System.Buffers.ArrayPool`1.Rent");
    EXPECT_EQ(pooled.target, "System.Buffers.ArrayPool.Rent");
    EXPECT_EQ(externalCall("UnityEngine.Pool.ObjectPool<System.Int32>.Get").target, "UnityEngine.Pool.ObjectPool.Get");
}

TEST(CodeRuleFile, ShipsRulesThatMatchByFullNameOrNamespace) {
    const CodeRules& rules = CodeRules::embedded();
    ASSERT_FALSE(rules.rules().empty());
    ASSERT_TRUE(rules.match("System.GC.Collect"));
    EXPECT_EQ(rules.match("System.GC.Collect")->ruleId(), "code.forced_cleanup");
    ASSERT_TRUE(rules.match("UnityEngine.Pool.ObjectPool.Get"));
    EXPECT_EQ(rules.match("UnityEngine.Pool.ObjectPool.Get")->family, "object_pool");
    EXPECT_FALSE(rules.match("System.GC.CollectionCount"));
    EXPECT_FALSE(rules.match("Game.GC.Collect"));
}

TEST(CodeRuleFile, RefusesDocumentsThatAreNotRight) {
    const json good = {{"schema", "ludoris.code_rules/1.0"}, {"rulesetVersion", "1"},
                       {"rules", json::array({{{"family", "a"}, {"version", "1"}, {"label", "A"}, {"meaning", "M"}, {"can", "c"},
                                               {"subsystem", "memory_api"}, {"targets", {"X.Y"}}}})}};
    EXPECT_TRUE(CodeRules::parse(good));
    for (const auto& [pointer, value] : std::vector<std::pair<std::string, json>>{
             {"/schema", "other"}, {"/rules/0/subsystem", "nonsense"}, {"/rules/0/targets", json::array()},
             {"/rules/0/label", ""}, {"/rules/0/targets", {"X.Y", "X.Y"}}}) {
        json bad = good;
        bad[json::json_pointer(pointer)] = value;
        EXPECT_FALSE(CodeRules::parse(bad)) << pointer;
    }
}

// ---------------- the graph from .NET assemblies ----------------

struct Assembly {
    ManagedGraphBuilder& builder;
    std::uint32_t nextMethod = 1;

    void type(std::uint32_t row, const std::string& fullName, std::uint32_t methods, std::uint32_t enclosing = 0) {
        const auto dot = fullName.find_last_of('.');
        json entry = {{"token", token("02", row)},
                      {"full_name", fullName},
                      {"name", dot == std::string::npos || fullName.front() == '<' ? fullName : fullName.substr(dot + 1)},
                      {"enclosing_type_token", enclosing ? json(token("02", enclosing)) : json(nullptr)},
                      {"method_list", {{"first_row", nextMethod}, {"count", methods}}}};
        nextMethod += methods;
        builder.add("types", entry);
    }
    // A call to a method of the same assembly.
    void local(std::uint32_t from, const std::string& caller, std::uint32_t to, const std::string& name, const char* opcode = "call") {
        builder.add("call_edges", {{"caller_token", token("06", from)}, {"caller", caller}, {"opcode", opcode},
                                   {"target_kind", "method-def"}, {"target_token", token("06", to)}, {"target_name", name}});
    }
    void external(std::uint32_t from, const std::string& caller, const std::string& type, const std::string& name,
                  const char* opcode = "call") {
        builder.add("call_edges", {{"caller_token", token("06", from)}, {"caller", caller}, {"opcode", opcode},
                                   {"target_kind", "member-ref"}, {"target_token", token("0a", 1)},
                                   {"target_declaring_type", type}, {"target_name", name}});
    }
};

std::vector<std::string> observed(const CodeFindings& f) {
    std::vector<std::string> out;
    for (const auto& e : f.evidence) out.push_back(e.observed + " [" + e.peField.value_or("") + "]");
    std::sort(out.begin(), out.end());
    return out;
}

CodeFindings unityFacts(const CodeGraph& graph) {
    FindingsInput input;
    input.relativePaths.assign(graph.files.size(), "Game_Data\\Managed\\Assembly-CSharp.dll");
    return findCodeFacts(graph, CodeRules::embedded(), input);
}

TEST(ManagedCode, FollowsPerFrameCodeAndKeepsCoroutinesApart) {
    ManagedGraphBuilder builder;
    builder.beginFile("Assembly-CSharp.dll");
    Assembly a{builder};
    a.type(1, "Game.Spawner", 3);          // 1 .ctor, 2 Update, 3 Load
    a.type(2, "<Load>d__0", 2, 1);         // 4 .ctor, 5 MoveNext
    a.type(3, "<>c", 1, 1);                // 6 <Update>b__1_0
    a.external(1, "Game.Spawner..ctor", "UnityEngine.MonoBehaviour", ".ctor");
    a.local(2, "Game.Spawner.Update", 3, "Load");
    a.local(2, "Game.Spawner.Update", 6, "<Update>b__1_0", "ldftn");
    a.local(3, "Game.Spawner.Load", 4, ".ctor", "newobj");
    a.external(5, "<Load>d__0.MoveNext", "UnityEngine.AssetBundle", "LoadFromFileAsync");
    a.external(6, "<>c.<Update>b__1_0", "UnityEngine.Object", "Instantiate");
    // Taking a pointer to something is not calling it.
    a.external(2, "Game.Spawner.Update", "System.GC", "Collect", "ldftn");
    builder.endFile();
    const CodeFindings f = unityFacts(builder.finish());
    EXPECT_EQ(observed(f), (std::vector<std::string>{
                               "Spawner.Load (coroutine or async) > AssetBundle.LoadFromFileAsync [call]",
                               "Spawner.Update > Object.Instantiate [per_frame]"}))
        << "a lambda belongs to the function it is written in; a coroutine's body is not per-frame code";
    for (const auto& e : f.evidence) {
        EXPECT_EQ(e.source, "game_code");
        EXPECT_EQ(e.strength, EvidenceStrength::Strong);
        EXPECT_EQ(e.moduleName, "Assembly-CSharp.dll");
    }
}

TEST(ManagedCode, SaysNamedLikeWhenTheClassIsNotTheEnginesAndJoinsAssemblies) {
    ManagedGraphBuilder builder;
    builder.beginFile("Assembly-CSharp.dll");
    {
        Assembly a{builder};
        a.type(1, "Game.Ticker", 1);
        a.external(1, "Game.Ticker.Update", "Game.Lib.Helper", "Clean");
    }
    builder.endFile();
    builder.beginFile("Lib.dll");
    {
        Assembly b{builder};
        b.type(1, "Game.Lib.Helper", 1);
        b.external(1, "Game.Lib.Helper.Clean", "System.GC", "Collect");
    }
    builder.endFile();
    builder.beginFile("Broken.dll");
    {
        Assembly c{builder};
        c.type(1, "Game.Gone", 1);
        c.external(1, "Game.Gone.Update", "System.IO.File", "ReadAllBytes");
    }
    builder.discardFile();
    const CodeGraph graph = builder.finish();
    EXPECT_EQ(graph.files.size(), 2u);
    const CodeFindings f = unityFacts(graph);
    ASSERT_EQ(observed(f), std::vector<std::string>{"Ticker.Update > Helper.Clean > GC.Collect [per_frame_named]"});
    EXPECT_EQ(f.evidence[0].strength, EvidenceStrength::Weak);
    EXPECT_EQ(f.evidence[0].moduleName, "Lib.dll") << "the row names the file that holds the call";
    EXPECT_NE(f.evidence[0].conclusion.find("not confirmed"), std::string::npos);
}

TEST(ManagedCode, StopsAtFourCallsAndEndsInCycles) {
    ManagedGraphBuilder builder;
    builder.beginFile("Assembly-CSharp.dll");
    Assembly a{builder};
    a.type(1, "Game.Deep", 6);   // 1 Update, 2 B, 3 C, 4 D, 5 E, 6 .ctor
    a.external(6, "Game.Deep..ctor", "UnityEngine.MonoBehaviour", ".ctor");
    a.local(1, "Game.Deep.Update", 2, "B");
    a.local(2, "Game.Deep.B", 3, "C");
    a.local(3, "Game.Deep.C", 4, "D");
    a.local(4, "Game.Deep.D", 5, "E");
    a.local(2, "Game.Deep.B", 1, "Update");   // a cycle
    a.external(4, "Game.Deep.D", "System.GC", "Collect");                      // the fourth call
    a.external(5, "Game.Deep.E", "System.IO.File", "ReadAllBytes");            // a fifth: too far
    builder.endFile();
    EXPECT_EQ(observed(unityFacts(builder.finish())),
              (std::vector<std::string>{"Deep.E > File.ReadAllBytes [call]",
                                        "Deep.Update > Deep.B > Deep.C > Deep.D > GC.Collect [per_frame]"}));
}

TEST(ManagedCode, ShowsAtMostTwelveRowsAFamilyPerFrameFirstAndCountsThemAll) {
    ManagedGraphBuilder builder;
    builder.beginFile("Assembly-CSharp.dll");
    Assembly a{builder};
    a.type(1, "Game.Many", 22);
    for (std::uint32_t m = 1; m <= 20; ++m)
        a.external(m, "Game.Many.M" + std::to_string(m), "System.IO.File", "ReadAllBytes");
    a.external(21, "Game.Many.Update", "System.IO.File", "ReadAllText");
    a.external(22, "Game.Many..ctor", "UnityEngine.MonoBehaviour", ".ctor");
    builder.endFile();
    const CodeFindings f = unityFacts(builder.finish());
    ASSERT_EQ(f.evidence.size(), kRowsPerFamily);
    EXPECT_EQ(f.evidence[0].observed, "Many.Update > File.ReadAllText");
    EXPECT_EQ(f.counts.at("families").at("blocking_load").at("total"), 21);
    EXPECT_EQ(f.counts.at("families").at("blocking_load").at("perFrame"), 1);
}

TEST(ManagedCode, GivesOnlyCountsWhenNamesAreScrambled) {
    ManagedGraphBuilder builder;
    builder.beginFile("Assembly-CSharp.dll");
    Assembly a{builder};
    for (std::uint32_t i = 1; i <= 30; ++i) a.type(i, i <= 14 ? std::string(1, static_cast<char>('a' + i)) : "Readable" + std::to_string(i), 1);
    a.external(1, "b.Update", "System.GC", "Collect");
    builder.endFile();
    const CodeFindings f = unityFacts(builder.finish());
    EXPECT_TRUE(f.scrambled);
    EXPECT_TRUE(f.evidence.empty());
    EXPECT_EQ(f.counts.at("families").at("forced_cleanup").at("total"), 1);
}

TEST(ManagedCode, TakesPerFrameFunctionsOfXnaFromTheirSignature) {
    ManagedGraphBuilder builder;
    builder.beginFile("Game.exe");
    Assembly a{builder};
    a.type(1, "Game.Main", 3);   // 1 Update(GameTime), 2 Draw(), 3 .ctor
    a.external(1, "Game.Main.Update", "System.GC", "Collect");
    a.external(2, "Game.Main.Draw", "System.IO.File", "ReadAllBytes");
    a.external(3, "Game.Main..ctor", "Microsoft.Xna.Framework.Game", ".ctor");
    builder.add("methods", {{"token", token("06", 1)},
                            {"signature", {{"parameter_types", {"class:4 (Microsoft.Xna.Framework.GameTime)"}}}}});
    builder.endFile();
    const CodeGraph graph = builder.finish();
    FindingsInput input;
    input.engine = Engine::Xna;
    EXPECT_EQ(observed(findCodeFacts(graph, CodeRules::embedded(), input)),
              (std::vector<std::string>{"Main.Draw > File.ReadAllBytes [call]", "Main.Update > GC.Collect [per_frame]"}));
}

// ---------------- IL2CPP names and addresses ----------------

Il2cppProgram program() {
    Il2cppProgram p;
    const auto add = [&](const char* section, json e) { p.add(section, e); };
    add("images", {{"name", "mscorlib.dll"}, {"type_start", 0}, {"type_count", 3}});
    add("images", {{"name", "UnityEngine.CoreModule.dll"}, {"type_start", 3}, {"type_count", 2}});
    add("images", {{"name", "Assembly-CSharp.dll"}, {"type_start", 5}, {"type_count", 1}});
    for (const auto& [space, name] : std::vector<std::pair<std::string, std::string>>{
             {"System", "GC"}, {"System.IO", "File"}, {"System", "Other"}, {"UnityEngine", "MonoBehaviour"},
             {"UnityEngine", "Behaviour"}, {"Game", "Spawner"}})
        add("types", {{"namespace", space}, {"name", name}, {"declaring_type", -1}});
    const std::vector<std::tuple<const char*, int, const char*>> methods{
        {"Collect", 0, "0x2000"},       // 0
        {"ReadAllBytes", 1, "0x3000"},  // 1: shares its address with a function no rule knows
        {"Nothing", 2, "0x3000"},       // 2
        {".ctor", 3, "0x4000"},         // 3: merged with Behaviour's
        {".ctor", 4, "0x4000"},         // 4
        {"Update", 5, "0x1000"},        // 5
        {".ctor", 5, "0x1100"},         // 6
    };
    for (const auto& [name, type, rva] : methods) add("methods", {{"name", name}, {"declaring_type", type}});
    for (const auto& [name, type, rva] : methods) add("method_addresses", {{"state", "code"}, {"rva", rva}});
    return p;
}

TEST(Il2cppGraph, NeverPicksOneNameOfASharedAddress) {
    const Il2cppProgram p = program();
    EXPECT_EQ(p.gameFunctionStarts(), (std::vector<std::uint32_t>{0x1000, 0x1100}));
    const CallMap calls{{0x1000, {0x2000, 0x3000}}, {0x1100, {0x4000}}};
    const CodeGraph graph = buildIl2cppGraph(p, CodeRules::embedded(), calls);
    EXPECT_EQ(graph.calls, 3u);
    EXPECT_EQ(graph.ambiguousCalls, 1u);
    FindingsInput input;
    input.il2cpp = true;
    const CodeFindings f = findCodeFacts(graph, CodeRules::embedded(), input);
    EXPECT_EQ(observed(f), std::vector<std::string>{"Spawner.Update > GC.Collect [per_frame]"})
        << "the merged constructor still confirms the class; File.ReadAllBytes is not claimed";
    EXPECT_EQ(f.evidence[0].rva, 0x1000u);
    EXPECT_NE(f.evidence[0].explanation.find("not seen"), std::string::npos);
}

// ---------------- the function table and the call scan ----------------

// One section at RVA 0x1000 that holds code, unwind data and the function table.
struct Image {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x1000, 0xCC);
    PeInfo pe;
    Image() {
        pe.machine = PeMachine::X64;
        pe.sections.push_back({".text", 0x1000, 0x1000, 0x1000, 0x200, 0});
        pe.fileSize = 0x1200;
        pe.sizeOfHeaders = 0x200;
    }
    void put32(std::uint32_t rva, std::uint32_t v) { std::memcpy(bytes.data() + (rva - 0x1000), &v, 4); }
    void call(std::uint32_t at, std::uint32_t target, std::uint8_t opcode = 0xE8) {
        bytes[at - 0x1000] = opcode;
        put32(at + 1, target - (at + 5));
    }
    void function(std::size_t index, std::uint32_t begin, std::uint32_t end, std::uint32_t unwind) {
        const std::uint32_t at = 0x1800 + static_cast<std::uint32_t>(index) * 12;
        put32(at, begin);
        put32(at + 4, end);
        put32(at + 8, unwind);
        pe.exceptionRva = 0x1800;
        pe.exceptionSize = std::max<std::uint32_t>(pe.exceptionSize, static_cast<std::uint32_t>(index + 1) * 12);
    }
    void unwind(std::uint32_t rva, std::uint8_t flags, std::uint8_t codes = 0) {
        bytes[rva - 0x1000] = static_cast<std::uint8_t>(1 | (flags << 3));
        bytes[rva - 0x1000 + 1] = 0;
        bytes[rva - 0x1000 + 2] = codes;
        bytes[rva - 0x1000 + 3] = 0;
    }
    class Source final : public ByteSource {
    public:
        explicit Source(const std::vector<std::uint8_t>& section) : data_(0x200, 0) { data_.insert(data_.end(), section.begin(), section.end()); }
        std::uint64_t size() const override { return data_.size(); }
        Status read(std::uint64_t offset, void* to, std::size_t length) const override {
            if (offset > data_.size() || length > data_.size() - offset)
                return makeError(ErrorCode::ParseError, Subsystem::Inspection, "truncated");
            std::memcpy(to, data_.data() + offset, length);
            return Ok();
        }
        std::vector<std::uint8_t> data_;
    };
};

TEST(CallScanning, CreditsSplitOffStretchesToTheirFunctionAndTakesOnlyKnownStarts) {
    Image image;
    image.call(0x1000, 0x1100);        // a call to a known function
    image.call(0x1005, 0x1111);        // into the middle of one: not taken
    image.call(0x1200, 0x1140, 0xE9);  // a jump from a split-off stretch
    image.unwind(0x1700, 0);
    image.unwind(0x1710, 4, 1);        // chained: one code, padded to two, then the parent entry
    image.put32(0x1718, 0x1000);
    image.put32(0x171C, 0x1020);
    image.put32(0x1720, 0x1700);
    image.function(0, 0x1000, 0x1020, 0x1700);
    image.function(1, 0x1200, 0x1220, 0x1710);
    Image::Source source(image.bytes);
    const auto scan = scanCalls(source, image.pe, {0x1000, 0x1900}, {0x1000, 0x1100, 0x1140}, {});
    ASSERT_TRUE(scan) << scan.error().userMessage;
    EXPECT_EQ(scan.value().functions, 1u);
    EXPECT_EQ(scan.value().withoutBounds, 1u);
    ASSERT_EQ(scan.value().calls.count(0x1000), 1u);
    EXPECT_EQ(scan.value().calls.at(0x1000), (std::vector<std::uint32_t>{0x1100, 0x1140}));
}

TEST(CallScanning, TakesOnlyTheJumpOfAFunctionTheTableDoesNotDescribe) {
    Image image;
    image.call(0x1010, 0x1100, 0xE9);   // a one-line method: jumps away
    image.call(0x1020, 0x1100);         // no frame, so these bytes cannot be a call
    image.call(0x1040, 0x1140, 0xE9);   // past the next function's start: not this one's
    image.unwind(0x1700, 0);
    image.function(0, 0x1300, 0x1320, 0x1700);
    Image::Source source(image.bytes);
    const auto scan = scanCalls(source, image.pe, {0x1010, 0x1020}, {0x1010, 0x1020, 0x1030, 0x1100, 0x1140}, {});
    ASSERT_TRUE(scan);
    EXPECT_EQ(scan.value().withoutBounds, 2u);
    ASSERT_EQ(scan.value().calls.size(), 1u);
    EXPECT_EQ(scan.value().calls.at(0x1010), std::vector<std::uint32_t>{0x1100});
}

TEST(CallScanning, LeavesOutWhatACorruptTableCannotSay) {
    Image image;
    image.function(0, 0x1000, 0x1020, 0x9000);   // unwind data outside the file
    image.function(1, 0x1040, 0x1030, 0x1700);   // ends before it starts
    image.unwind(0x1710, 4);                     // chains to itself
    image.put32(0x1714, 0x1060);
    image.put32(0x1718, 0x1070);
    image.put32(0x171C, 0x1710);
    image.function(2, 0x1060, 0x1070, 0x1710);
    image.function(3, 0x1080, 0x1090, 0x1801);   // indirect, pointing at entry 0, which cannot be followed
    Image::Source source(image.bytes);
    const auto ranges = readFunctionRanges(source, image.pe);
    ASSERT_TRUE(ranges);
    EXPECT_TRUE(ranges.value().empty());

    PeInfo none = image.pe;
    none.exceptionSize = 0;
    EXPECT_FALSE(readFunctionRanges(source, none));
    PeInfo outside = image.pe;
    outside.exceptionSize = 0x100000;
    EXPECT_FALSE(readFunctionRanges(source, outside));
    EXPECT_EQ(readFunctionRanges(source, image.pe, 1).error().code, ErrorCode::LimitExceeded);
    PeInfo arm = image.pe;
    arm.machine = PeMachine::Arm64;
    EXPECT_EQ(readFunctionRanges(source, arm).error().code, ErrorCode::Unsupported);
}

TEST(CallScanning, SurvivesTheFileEndingAnywhere) {
    Image image;
    image.call(0x1000, 0x1100);
    image.unwind(0x1700, 0);
    image.function(0, 0x1000, 0x1020, 0x1700);
    for (std::size_t keep = 0; keep <= image.bytes.size(); keep += 97) {
        Image::Source source(image.bytes);
        source.data_.resize(0x200 + keep);
        (void)scanCalls(source, image.pe, {0x1000}, {0x1100}, {});   // any answer, never a fault
    }
}

// ---------------- which files are read ----------------

class LayoutTest : public ::testing::Test {
protected:
    LayoutTest() : dir_("layout") {
        ludoris::testing::PeBuilder native;
        writeFile(dir_ / L"Game.exe", native.build());
    }
    fs::path exe() const { return dir_ / L"Game.exe"; }
    TempDir dir_;
};

TEST_F(LayoutTest, FindsEachKindOfBuild) {
    EXPECT_EQ(detectCodeLayout(exe()).kind, CodeKind::Native);

    ludoris::testing::PeBuilder managed;
    managed.clrHeader = true;
    writeFile(dir_ / L"Game.dll", managed.build());
    auto layout = detectCodeLayout(exe());
    EXPECT_EQ(layout.kind, CodeKind::DotNet);
    ASSERT_EQ(layout.assemblies.size(), 1u);
    EXPECT_EQ(layout.assemblies[0].filename(), L"Game.dll");

    const fs::path folder = dir_ / L"Game_Data" / L"Managed";
    fs::create_directories(folder);
    for (const char* name : {"mscorlib.dll", "System.Core.dll", "UnityEngine.dll", "Unity.TextMeshPro.dll", "Mono.Security.dll",
                             "Small.dll", "Assembly-CSharp.dll", "Assembly-CSharp-firstpass.dll"})
        writeText(folder / name, "x");
    writeText(folder / L"Large.dll", std::string(100, 'x'));
    layout = detectCodeLayout(exe());
    EXPECT_EQ(layout.kind, CodeKind::UnityMono);
    std::vector<std::string> names;
    for (const auto& a : layout.assemblies) names.push_back(a.filename().string());
    EXPECT_EQ(names, (std::vector<std::string>{"Assembly-CSharp-firstpass.dll", "Assembly-CSharp.dll", "Large.dll", "Small.dll"}));
    for (int i = 0; i < 12; ++i) writeText(folder / ("Extra" + std::to_string(i) + ".dll"), "xx");
    layout = detectCodeLayout(exe());
    EXPECT_EQ(layout.assemblies.size(), kMaxAssemblies);
    EXPECT_FALSE(layout.notes.empty());

    // IL2CPP wins over left-over managed files; the "do not ship" folder is never looked at.
    writeText(dir_ / L"GameAssembly.dll", "x");
    EXPECT_EQ(detectCodeLayout(exe()).kind, CodeKind::UnityMono) << "without the metadata it is not IL2CPP";
    fs::create_directories(dir_ / L"Game_Data" / L"il2cpp_data" / L"Metadata");
    writeText(dir_ / L"Game_Data" / L"il2cpp_data" / L"Metadata" / L"global-metadata.dat", "x");
    layout = detectCodeLayout(exe());
    EXPECT_EQ(layout.kind, CodeKind::UnityIl2cpp);
    EXPECT_TRUE(layout.assemblies.empty());
}

// ---------------- the analyzer with a stand-in for REA ----------------

struct ScriptedRunner final : IReaRunner {
    std::function<Result<std::string>(const ManagedRequest&)> managed;
    std::function<Result<std::string>(const Il2cppRequest&)> il2cpp;
    std::vector<bool> linked;

    Result<ReaRun> give(Result<std::string> report, const Sink& sink) {
        if (!report) return report.error();
        sink(report.value());
        return ReaRun{};
    }
    Result<ReaRun> run(const ManagedRequest& r, const Sink& sink, std::stop_token) override { return give(managed(r), sink); }
    Result<ReaRun> run(const Il2cppRequest& r, const Sink& sink, std::stop_token) override {
        linked.push_back(r.link);
        return give(il2cpp(r), sink);
    }
};

class AnalyzerTest : public LayoutTest {
protected:
    Result<DeepOutcome> analyze(std::function<bool(const fs::path&)> running = {}) {
        GameCodeOptions options;
        options.runner = &runner_;
        options.isRunning = std::move(running);
        auto root = storage::DataRoot::open(dir_ / L"data").value();
        GameCodeAnalyzer analyzer(root, options, nullptr);
        return analyzer.analyze(exe(), "unused", {});
    }
    void makeIl2cpp() {
        ludoris::testing::PeBuilder binary;
        writeFile(dir_ / L"GameAssembly.dll", binary.build());
        fs::create_directories(dir_ / L"Game_Data" / L"il2cpp_data" / L"Metadata");
        writeText(dir_ / L"Game_Data" / L"il2cpp_data" / L"Metadata" / L"global-metadata.dat", "metadata");
    }
    static std::string il2cppReport(const Il2cppRequest& r) {
        json result = {{"images", {{{"name", "Assembly-CSharp.dll"}, {"type_start", 0}, {"type_count", 1}}}},
                       {"types", {{{"namespace", "Game"}, {"name", "Spawner"}, {"declaring_type", -1}}}},
                       {"methods", {{{"name", "Update"}, {"declaring_type", 0}}}},
                       {"method_addresses", r.link ? json::array({{{"state", "code"}, {"rva", "0x1000"}}}) : json::array()}};
        if (r.link) result["binary"] = {{"artifact", {{"sha256", r.binarySha256}}}};
        return json{{"evidence_format", 2}, {"operation", "inspect_il2cpp_metadata"},
                    {"subject", {{"identity", {{"sha256", r.metadataSha256}}}}}, {"normalized_result", result}}
            .dump();
    }
    ScriptedRunner runner_;
};

TEST_F(AnalyzerTest, AsksForNamesOnlyWhenTheLinkedReportIsTooLargeAndSaysCallsWereNotRead) {
    makeIl2cpp();
    runner_.il2cpp = [](const Il2cppRequest& r) -> Result<std::string> {
        if (r.link) return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "too large");
        return il2cppReport(r);
    };
    const auto out = analyze();
    ASSERT_TRUE(out) << out.error().userMessage;
    EXPECT_EQ(runner_.linked, (std::vector<bool>{true, false}));
    EXPECT_TRUE(out.value().analysisIncomplete);
    EXPECT_TRUE(out.value().evidence.empty());
    EXPECT_EQ(out.value().details.at("counts").at("classes"), 1);
    EXPECT_NE(json(out.value().notes).dump().find("could not be read"), std::string::npos);
}

TEST_F(AnalyzerTest, IsUnavailableWhenEvenTheNamesCannotBeRead) {
    makeIl2cpp();
    runner_.il2cpp = [](const Il2cppRequest&) -> Result<std::string> {
        return makeError(ErrorCode::LimitExceeded, Subsystem::Inspection, "too large");
    };
    const auto out = analyze();
    ASSERT_FALSE(out);
    EXPECT_EQ(out.error().code, ErrorCode::LimitExceeded);
}

TEST_F(AnalyzerTest, GoesOnPastAnAssemblyItCannotReadAndRefusesWhileTheGameRuns) {
    const fs::path folder = dir_ / L"Game_Data" / L"Managed";
    fs::create_directories(folder);
    writeText(folder / L"Assembly-CSharp.dll", "one");
    writeText(folder / L"Other.dll", "two");
    runner_.managed = [](const ManagedRequest& r) -> Result<std::string> {
        EXPECT_FALSE(r.withMethods);
        if (r.assembly.filename() == L"Other.dll") return makeError(ErrorCode::Timeout, Subsystem::Inspection, "too slow");
        // \u202e turns the text direction around.
        json report = json::parse(R"({"evidence_format":2,"operation":"inspect_managed_members","subject":{"identity":{}},
            "normalized_result":{"coverage":{"state":"complete"},
            "types":[{"token":"0x02000001","full_name":"Spawner\u202e","name":"Spawner","method_list":{"first_row":1,"count":1}}],
            "call_edges":[{"caller_token":"0x06000001","caller":"Spawner\u202e.Update","opcode":"call","target_kind":"member-ref",
                           "target_declaring_type":"System.GC","target_name":"Collect"}]}})");
        report["subject"]["identity"]["sha256"] = r.sha256;
        return report.dump();
    };
    const auto out = analyze();
    ASSERT_TRUE(out) << out.error().userMessage;
    EXPECT_TRUE(out.value().analysisIncomplete);
    ASSERT_EQ(out.value().evidence.size(), 1u);
    EXPECT_EQ(out.value().evidence[0].observed, "Spawner.Update > GC.Collect") << "no direction character reaches the screen";
    EXPECT_EQ(out.value().evidence[0].fileRelpath, "Game_Data\\Managed\\Assembly-CSharp.dll");
    EXPECT_EQ(out.value().details.at("kind"), "unity_mono");
    EXPECT_EQ(out.value().details.at("files").size(), 1u);

    const auto refused = analyze([](const fs::path&) { return true; });
    ASSERT_FALSE(refused);
    EXPECT_EQ(refused.error().code, ErrorCode::Deferred);
}

}  // namespace
}  // namespace ludoris::inspection::gamecode
