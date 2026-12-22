#include "../../src/inspection/inspection_service.h"
#include "../../src/inspection/rules.h"
#include "../support/pe_builder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>

namespace ludoris::inspection {
namespace {

using testing::PeBuilder;

class MemorySource final : public ByteSource {
public:
    explicit MemorySource(std::vector<std::uint8_t> b) : bytes_(std::move(b)) {}
    std::uint64_t size() const override { return bytes_.size(); }
    Status read(std::uint64_t offset, void* dst, std::size_t length) const override {
        if (offset > bytes_.size() || length > bytes_.size() - offset)
            return makeError(ErrorCode::ParseError, Subsystem::Inspection, "truncated");
        if (length) std::memcpy(dst, bytes_.data() + offset, length);
        return Ok();
    }

private:
    std::vector<std::uint8_t> bytes_;
};

PeInfo parsed(const PeBuilder& b) {
    MemorySource s(b.build());
    auto r = parsePe(s);
    EXPECT_TRUE(r.ok());
    return r.value();
}

std::vector<InspectionEvidence> run(const PeInfo* pe, const std::vector<ScanEntry>* scan, const std::string& exe = "game.exe") {
    EvaluationInput in;
    in.pe = pe;
    in.exeFileName = exe;
    in.exeRelPath = exe;
    in.scan = scan;
    return evaluateRules(embeddedRuleSet(), in);
}

bool hasRule(const std::vector<InspectionEvidence>& ev, const std::string& id) {
    return std::any_of(ev.begin(), ev.end(), [&](const auto& e) { return e.ruleId == id; });
}

nlohmann::json minimalRule() {
    return nlohmann::json::parse(R"({
      "schema":"ludoris.inspection_rules/1.0","rulesetVersion":"9.9.9",
      "rules":[{"ruleId":"t.one","version":"1.0.0","subsystem":"graphics_api","strength":"strong",
                "match":{"type":"import_dll","dll":"x.dll"},"label":"L","conclusion":"C"}]})");
}

TEST(RulesTest, EmbeddedRuleSetIsValidAndNamed) {
    const RuleSet& rs = embeddedRuleSet();
    EXPECT_FALSE(rs.rulesetVersion.empty());
    EXPECT_GE(rs.rules.size(), 60u);
    std::set<std::string> ids;
    for (const auto& r : rs.rules) {
        EXPECT_TRUE(ids.insert(r.ruleId).second) << "duplicate " << r.ruleId;
        EXPECT_FALSE(r.version.empty());
        EXPECT_FALSE(r.conclusion.empty()) << r.ruleId;
    }
}

TEST(RulesTest, NoRuleConcludesABottleneck) {
    for (const auto& r : embeddedRuleSet().rules) {
        for (const std::string& text : {r.label, r.conclusion}) {
            std::string l = text;
            std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            EXPECT_EQ(l.find("bottleneck"), std::string::npos) << r.ruleId;
            EXPECT_EQ(l.find("cpu bound"), std::string::npos) << r.ruleId;
            EXPECT_EQ(l.find("gpu bound"), std::string::npos) << r.ruleId;
            EXPECT_EQ(l.find("cpu-bound"), std::string::npos) << r.ruleId;
            EXPECT_EQ(l.find("gpu-bound"), std::string::npos) << r.ruleId;
        }
    }
}

TEST(RulesTest, ParseRejectsBadDocuments) {
    EXPECT_TRUE(parseRuleSet(minimalRule()).ok());
    auto wrongSchema = minimalRule();
    wrongSchema["schema"] = "ludoris.inspection_rules/2.0";
    EXPECT_FALSE(parseRuleSet(wrongSchema).ok());
    auto badArea = minimalRule();
    badArea["rules"][0]["subsystem"] = "bottleneck_class";
    EXPECT_FALSE(parseRuleSet(badArea).ok());
    auto extraField = minimalRule();
    extraField["rules"][0]["bottleneck"] = "gpu";
    EXPECT_FALSE(parseRuleSet(extraField).ok());
    auto dup = minimalRule();
    dup["rules"].push_back(dup["rules"][0]);
    EXPECT_FALSE(parseRuleSet(dup).ok());
    auto badType = minimalRule();
    badType["rules"][0]["match"]["type"] = "run_program";
    EXPECT_FALSE(parseRuleSet(badType).ok());
    auto noOperand = minimalRule();
    noOperand["rules"][0]["match"].erase("dll");
    EXPECT_FALSE(parseRuleSet(noOperand).ok());
    auto badStrength = minimalRule();
    badStrength["rules"][0]["strength"] = "none";
    EXPECT_FALSE(parseRuleSet(badStrength).ok());
    auto noConclusion = minimalRule();
    noConclusion["rules"][0]["conclusion"] = "";
    EXPECT_FALSE(parseRuleSet(noConclusion).ok());
    EXPECT_FALSE(parseRuleSet(nlohmann::json::array()).ok());
}

TEST(RulesTest, GlobMatching) {
    EXPECT_TRUE(globMatch("*.dll", "Foo.DLL"));
    EXPECT_TRUE(globMatch("ffx_fsr3_*.dll", "ffx_fsr3_x64.dll"));
    EXPECT_FALSE(globMatch("ffx_fsr3_*.dll", "ffx_fsr2_x64.dll"));
    EXPECT_TRUE(globMatch("a?c", "abc"));
    EXPECT_FALSE(globMatch("a?c", "ac"));
    EXPECT_TRUE(globMatch("*", ""));
    EXPECT_TRUE(globMatch("**x**", "abxcd"));
    EXPECT_FALSE(globMatch("x", "xx"));
}

TEST(RulesTest, ImportRulesProduceProvenance) {
    PeBuilder b;
    b.imports = {{"D3D11.dll", {"D3D11CreateDevice"}}, {"dxgi.dll", {"CreateDXGIFactory1"}}};
    const PeInfo pe = parsed(b);
    const auto ev = run(&pe, nullptr);
    ASSERT_TRUE(hasRule(ev, "gfx.d3d11"));
    ASSERT_TRUE(hasRule(ev, "gfx.dxgi"));
    EXPECT_FALSE(hasRule(ev, "gfx.d3d12"));
    for (const auto& e : ev) {
        EXPECT_FALSE(e.ruleId.empty());
        EXPECT_FALSE(e.ruleVersion.empty());
        EXPECT_FALSE(e.source.empty());
        EXPECT_FALSE(e.conclusion.empty());
        EXPECT_TRUE(e.peField.has_value() || e.fileRelpath.has_value() || e.moduleName.has_value());
        if (e.source == "pe_import") {
            EXPECT_TRUE(e.fileOffset.has_value());
            EXPECT_TRUE(e.rva.has_value());
        }
    }
}

TEST(RulesTest, DelayImportRulesMatch) {
    PeBuilder b;
    b.imports = {{"kernel32.dll", {"ExitProcess"}}};
    b.delayImports = {{"d3d12.dll", {"D3D12CreateDevice"}}};
    const PeInfo pe = parsed(b);
    const auto ev = run(&pe, nullptr);
    ASSERT_TRUE(hasRule(ev, "gfx.d3d12"));
    const auto it = std::find_if(ev.begin(), ev.end(), [](const auto& e) { return e.ruleId == "gfx.d3d12"; });
    EXPECT_EQ(it->source, "pe_delay_import");
}

TEST(RulesTest, FileRulesUseScanAndRespectRootOnly) {
    const std::vector<ScanEntry> scan = {{"nvngx_dlss.dll", false},
                                         {"bin\\amd_ags_x64.dll", false},
                                         {"sub\\vulkan-1.dll", false},
                                         {"Engine", true},
                                         {"Engine\\Binaries", true},
                                         {"Game_Data", true}};
    const auto ev = run(nullptr, &scan, "Game.exe");
    EXPECT_TRUE(hasRule(ev, "up.dlss"));
    EXPECT_TRUE(hasRule(ev, "ll.antilag"));          // nested match, where=any
    EXPECT_FALSE(hasRule(ev, "gfx.vulkan.file"));    // where=root, found only in a subfolder
    EXPECT_TRUE(hasRule(ev, "engine.unreal.engine_binaries"));
    EXPECT_TRUE(hasRule(ev, "engine.unity.data"));
    for (const auto& e : ev)
        if (e.source == "file_scan") EXPECT_TRUE(e.fileRelpath.has_value());
}

TEST(RulesTest, NoFolderScanMeansNoFileEvidence) {
    const auto ev = run(nullptr, nullptr, "Game.exe");
    for (const auto& e : ev) EXPECT_NE(e.source, "file_scan");
}

TEST(RulesTest, ManagedAndProtectorFieldRules) {
    PeBuilder b;
    b.clrHeader = true;
    b.imports = {{"mscoree.dll", {"_CorExeMain"}}};
    b.extraSections = {"UPX0"};
    const PeInfo pe = parsed(b);
    const auto ev = run(&pe, nullptr);
    EXPECT_TRUE(hasRule(ev, "runtime.managed"));
    EXPECT_TRUE(hasRule(ev, "prot.section_markers"));
    const auto it = std::find_if(ev.begin(), ev.end(), [](const auto& e) { return e.ruleId == "prot.section_markers"; });
    EXPECT_EQ(it->strength, EvidenceStrength::Weak);
}

TEST(RulesTest, EvaluationIsDeterministicExceptIds) {
    PeBuilder b;
    b.imports = {{"d3d11.dll", {"A"}}, {"vulkan-1.dll", {"vkCreateInstance"}}};
    const PeInfo pe = parsed(b);
    const auto a = run(&pe, nullptr);
    const auto c = run(&pe, nullptr);
    ASSERT_EQ(a.size(), c.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].ruleId, c[i].ruleId);
        EXPECT_EQ(a[i].observed, c[i].observed);
    }
}

TEST(RulesTest, MaxEvidenceCapsFileMatches) {
    std::vector<ScanEntry> scan;
    for (int i = 0; i < 40; ++i) scan.push_back({"x\\ffx_fsr3_" + std::to_string(i) + ".dll", false});
    const auto ev = run(nullptr, &scan);
    int n = 0;
    for (const auto& e : ev)
        if (e.ruleId == "fg.fsr3") ++n;
    EXPECT_GT(n, 0);
    EXPECT_LE(n, 100);
}

TEST(SummaryTest, NoEvidenceMeansExplicitUnknownEngine) {
    const auto s = InspectionService::summarize({});
    EXPECT_EQ(s["engine"]["status"], "unknown");
    EXPECT_TRUE(s["engine"]["candidates"].empty());
    EXPECT_FALSE(s.contains("bottleneck"));
}

TEST(SummaryTest, SingleFamilyIsLikelyAndMixedIsAmbiguous) {
    const std::vector<ScanEntry> unity = {{"UnityPlayer.dll", false}, {"Game_Data", true}};
    auto s1 = InspectionService::summarize(run(nullptr, &unity));
    EXPECT_EQ(s1["engine"]["status"], "likely");
    EXPECT_EQ(s1["engine"]["candidates"][0]["family"], "unity");

    const std::vector<ScanEntry> mixed = {{"UnityPlayer.dll", false}, {"Engine\\Binaries", true}};
    auto s2 = InspectionService::summarize(run(nullptr, &mixed));
    EXPECT_EQ(s2["engine"]["status"], "ambiguous");
    EXPECT_GE(s2["engine"]["candidates"].size(), 2u);
}

}  // namespace
}  // namespace ludoris::inspection
