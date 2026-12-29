// WP3 (GAME_INSIGHT_PLAN): names found in program files, code stored encrypted, limits, and the refusal it causes.
// Every program here is built by the test itself.
#include "../../src/inspection/inspection_service.h"
#include "../../src/inspection/signatures/signature_scan.h"
#include "../../src/inspection/steam_library.h"
#include "../../src/platform/uuid_gen.h"
#include "../../src/storage/profile_service.h"
#include "../support/pe_builder.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <fstream>
#include <random>

namespace ludoris::inspection {
namespace {

using storage::Store;
using testing::PeBuilder;
using testing::TempDir;

constexpr std::uint32_t kCode = 0x60000020;   // code, executable, readable

void writeBytes(const std::filesystem::path& p, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<std::uint8_t> text(const std::string& s) { return {s.begin(), s.end()}; }

std::vector<std::uint8_t> wideText(const std::string& s) {
    std::vector<std::uint8_t> out;
    for (const char c : s) {
        out.push_back(static_cast<std::uint8_t>(c));
        out.push_back(0);
    }
    return out;
}

std::vector<std::uint8_t> randomBytes(std::size_t n) {
    std::mt19937 rng(1234);
    std::vector<std::uint8_t> out(n);
    for (auto& b : out) b = static_cast<std::uint8_t>(rng());
    return out;
}

void append(std::vector<std::uint8_t>& to, const std::vector<std::uint8_t>& from) { to.insert(to.end(), from.begin(), from.end()); }

PeBuilder plain() {
    PeBuilder b;
    b.imports = {{"KERNEL32.dll", {"CreateFileW"}}};
    return b;
}

std::uint64_t countOf(const SignatureScanResult& r, const std::string& rule) {
    std::uint64_t n = 0;
    for (const auto& h : r.hits)
        if (h.ruleId == rule) n += h.count;
    return n;
}

SignatureScanResult scanFile(const std::filesystem::path& file, SignatureLimits limits = {}, std::stop_token stop = {}) {
    return scanSignatures({{file, "game.exe"}}, embeddedSignatureRules(), limits, stop);
}

const SectionEntropy* entropyOf(const SignatureScanResult& r, const std::string& section) {
    for (const auto& s : r.entropy)
        if (s.section == section) return &s;
    return nullptr;
}

TEST(SignatureRulesTest, EmbeddedTableParses) {
    const auto& set = embeddedSignatureRules();
    EXPECT_FALSE(set.rulesetVersion.empty());
    EXPECT_GE(set.rules.size(), 40u);
    for (const auto& r : set.rules) {
        EXPECT_EQ(r.ruleId.rfind("sig.", 0), 0u);
        EXPECT_FALSE(r.label.empty());
        EXPECT_FALSE(r.patterns.empty());
    }
}

TEST(SignatureRulesTest, BadDocumentsAreRefused) {
    EXPECT_FALSE(parseSignatureRules(nlohmann::json::array()).ok());
    const auto base = nlohmann::json::parse(R"({"schema":"ludoris.signature_rules/1.0","rulesetVersion":"1","conclusion":"c",
        "rules":[{"ruleId":"sig.a","area":"engine","label":"A","patterns":["abcd"]}]})");
    EXPECT_TRUE(parseSignatureRules(base).ok());
    auto shortPattern = base;
    shortPattern["rules"][0]["patterns"] = {"ab"};
    EXPECT_FALSE(parseSignatureRules(shortPattern).ok());
    auto badArea = base;
    badArea["rules"][0]["area"] = "nonsense";
    EXPECT_FALSE(parseSignatureRules(badArea).ok());
}

TEST(SignatureScanTest, CountsBytesAndUtf16) {
    TempDir dir("sig");
    PeBuilder b = plain();
    std::vector<std::uint8_t> data = text("..D3D12CreateDevice..D3D12CreateDevice..");
    append(data, wideText("VSync"));
    append(data, text(".?AVFoo@@.?AUBar@@"));
    b.dataSections = {{".rdata", data}};
    writeBytes(dir.path() / L"game.exe", b.build());
    const auto r = scanFile(dir.path() / L"game.exe");
    EXPECT_EQ(countOf(r, "sig.gfx.d3d12"), 2u);
    EXPECT_EQ(countOf(r, "sig.loop.vsync"), 1u);
    EXPECT_EQ(r.typeNames, 2u);
    EXPECT_EQ(r.modulesScanned, 1);
    EXPECT_FALSE(r.byteLimitReached);
}

TEST(SignatureScanTest, FindsStringsSplitAcrossReads) {
    TempDir dir("sig");
    PeBuilder b = plain();
    std::vector<std::uint8_t> data(4096 - 5, '.');
    append(data, text("D3D11CreateDevice"));
    b.dataSections = {{".rdata", data}};
    writeBytes(dir.path() / L"game.exe", b.build());
    SignatureLimits limits;
    limits.chunkBytes = 4096;
    EXPECT_EQ(countOf(scanFile(dir.path() / L"game.exe", limits), "sig.gfx.d3d11"), 1u);
}

TEST(SignatureScanTest, RandomCodeIsReportedEncryptedAndNotMatched) {
    TempDir dir("sig");
    PeBuilder b = plain();
    auto code = randomBytes(256 * 1024);
    const auto name = text("D3D12CreateDevice");
    std::copy(name.begin(), name.end(), code.begin() + 1000);
    b.dataSections = {{".locked", code, kCode}};
    writeBytes(dir.path() / L"game.exe", b.build());
    const auto r = scanFile(dir.path() / L"game.exe");
    const auto* e = entropyOf(r, ".locked");
    ASSERT_NE(e, nullptr);
    EXPECT_TRUE(e->encrypted());
    EXPECT_EQ(e->importedLibraries, 1);
    EXPECT_EQ(countOf(r, "sig.gfx.d3d12"), 0u);
}

TEST(SignatureScanTest, OrdinaryCodeIsNotEncrypted) {
    TempDir dir("sig");
    PeBuilder b = plain();
    b.dataSections = {{".code2", std::vector<std::uint8_t>(256 * 1024, 0), kCode}};
    writeBytes(dir.path() / L"game.exe", b.build());
    const auto r = scanFile(dir.path() / L"game.exe");
    const auto* e = entropyOf(r, ".code2");
    ASSERT_NE(e, nullptr);
    EXPECT_FALSE(e->encrypted());
}

TEST(SignatureScanTest, TruncatedSectionsAreReadAsFarAsTheyGo) {
    TempDir dir("sig");
    PeBuilder b = plain();
    b.dataSections = {{".rdata", text("D3D11CreateDevice"), 0x40000040, 0x100000}};
    writeBytes(dir.path() / L"game.exe", b.build());
    EXPECT_EQ(countOf(scanFile(dir.path() / L"game.exe"), "sig.gfx.d3d11"), 1u);
    writeBytes(dir.path() / L"short.exe", std::vector<std::uint8_t>{'M', 'Z'});
    EXPECT_EQ(scanFile(dir.path() / L"short.exe").modulesSkipped, 1);
}

TEST(SignatureScanTest, ByteTimeAndCancelLimits) {
    TempDir dir("sig");
    PeBuilder b = plain();
    b.dataSections = {{".rdata", std::vector<std::uint8_t>(64 * 1024, '.')}};
    writeBytes(dir.path() / L"game.exe", b.build());
    SignatureLimits bytes;
    bytes.maxBytes = 1000;
    const auto small = scanFile(dir.path() / L"game.exe", bytes);
    EXPECT_TRUE(small.byteLimitReached);
    EXPECT_LE(small.bytesRead, 1000u);
    SignatureLimits time;
    time.budget = std::chrono::milliseconds(0);
    EXPECT_TRUE(scanFile(dir.path() / L"game.exe", time).timedOut);
    std::stop_source stop;
    stop.request_stop();
    EXPECT_TRUE(scanFile(dir.path() / L"game.exe", {}, stop.get_token()).canceled);
}

TEST(SignatureScanTest, ASixHundredMegabyteFileStopsAtTheByteLimit) {
    TempDir dir("sig");
    constexpr std::uint32_t kRaw = 600u * 1024 * 1024;
    PeBuilder b = plain();
    b.dataSections = {{".rdata", {}, 0x40000040, kRaw}};
    const auto file = dir.path() / L"big.exe";
    const auto head = b.build();
    writeBytes(file, head);
    // Extend it as a sparse file: the length is real, the bytes are not written.
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ASSERT_NE(h, INVALID_HANDLE_VALUE);
    DWORD done = 0;
    DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &done, nullptr);
    LARGE_INTEGER end{};
    end.QuadPart = static_cast<LONGLONG>(head.size()) + kRaw;
    ASSERT_TRUE(SetFilePointerEx(h, end, nullptr, FILE_BEGIN));
    ASSERT_TRUE(SetEndOfFile(h));
    CloseHandle(h);
    const auto r = scanFile(file);
    EXPECT_TRUE(r.byteLimitReached || r.timedOut);
    EXPECT_LE(r.bytesRead, 512ull * 1024 * 1024);
}

struct NeverDeep final : IDeepAnalyzer {
    int calls = 0;
    MetricStatus capabilityStatus(const std::filesystem::path&, std::string&) const override { return MetricStatus::Ok; }
    Result<DeepOutcome> analyze(const std::filesystem::path&, const std::string&, std::stop_token) override {
        ++calls;
        return DeepOutcome{};
    }
};

struct Inspected {
    TempDir dir{"sig_service"};
    std::unique_ptr<Store> store;
    NeverDeep deep;

    Inspected() {
        auto s = Store::open(dir.path() / L"data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
    }

    Result<InspectionResult> run(const std::filesystem::path& exe) {
        storage::ProfileService profiles(*store);
        storage::AddGameRequest req;
        req.path = exe;
        req.consentToSavePath = true;
        auto added = profiles.add(req);
        EXPECT_TRUE(added.ok() && added.value().profile) << "the game was not added";
        InspectionService service(*store, &deep);
        InspectOptions o;
        o.deep = true;
        o.confirmAuthorized = true;
        return service.inspect(added.value().profile->id, o);
    }
};

bool hasRule(const InspectionResult& r, const std::string& id) {
    return std::any_of(r.evidence.begin(), r.evidence.end(), [&](const InspectionEvidence& e) { return e.ruleId == id; });
}

TEST(SignatureServiceTest, EncryptedCodeIsExplainedAndNotAnalyzed) {
    Inspected env;
    PeBuilder b = plain();
    b.dataSections = {{".locked", randomBytes(256 * 1024), kCode}};
    const auto exe = env.dir.path() / L"games" / L"Locked" / L"locked.exe";
    writeBytes(exe, b.build());
    auto result = env.run(exe);
    ASSERT_TRUE(result.ok()) << result.error().userMessage;
    EXPECT_TRUE(hasRule(result.value(), "prot.code_encrypted"));
    EXPECT_TRUE(hasRule(result.value(), "prot.code_unpacked_at_start"));
    EXPECT_TRUE(result.value().record.facts["summary"]["hasEncryptedCode"].get<bool>());
    EXPECT_EQ(result.value().record.facts["deep"]["status"], "refused");
    EXPECT_NE(result.value().record.facts["deep"]["reason"].get<std::string>().find("encrypted"), std::string::npos);
    EXPECT_EQ(env.deep.calls, 0);
}

TEST(SignatureServiceTest, NamesBecomeEvidenceAndOrdinaryProgramsAreAnalyzed) {
    Inspected env;
    PeBuilder b = plain();
    b.dataSections = {{".rdata", text("..mimalloc..D3D12SerializeRootSignature..")}};
    const auto exe = env.dir.path() / L"games" / L"Plain" / L"plain.exe";
    writeBytes(exe, b.build());
    auto result = env.run(exe);
    ASSERT_TRUE(result.ok()) << result.error().userMessage;
    EXPECT_TRUE(hasRule(result.value(), "sig.mem.mimalloc"));
    EXPECT_TRUE(hasRule(result.value(), "sig.gfx.root_signature"));
    EXPECT_FALSE(hasRule(result.value(), "prot.code_encrypted"));
    EXPECT_EQ(env.deep.calls, 1);
}

TEST(SignatureServiceTest, FunctionCountComesFromARealProgramsTable) {
    Inspected env;
    const auto exe = env.dir.path() / L"games" / L"Fx" / L"fx.exe";
    std::filesystem::create_directories(exe.parent_path());
    std::filesystem::copy_file(std::filesystem::path(LUDORIS_FX_GFX), exe);
    auto result = env.run(exe);
    ASSERT_TRUE(result.ok()) << result.error().userMessage;
    EXPECT_GT(result.value().record.facts["pe"].value("functionCount", 0), 0);
}

TEST(SteamLibraryTest, FindsTheGameThroughItsManifest) {
    TempDir dir("steam");
    const auto apps = dir.path() / L"Library" / L"steamapps";
    std::filesystem::create_directories(apps / L"common" / L"My Game" / L"bin");
    std::ofstream(apps / L"appmanifest_42.acf") << "\"AppState\"\n{\n\t\"appid\"\t\t\"42\"\n\t\"installdir\"\t\t\"My Game\"\n}\n";
    const auto game = steamGameFor(apps / L"common" / L"My Game" / L"bin" / L"game.exe");
    ASSERT_TRUE(game.has_value());
    EXPECT_EQ(game->appId, "42");
    EXPECT_EQ(game->shaderCacheFolder, apps / L"shadercache" / L"42");
    EXPECT_FALSE(steamGameFor(dir.path() / L"elsewhere" / L"game.exe").has_value());
}

}  // namespace
}  // namespace ludoris::inspection
