#include "../../src/inspection/pe_parser.h"
#include "../support/pe_builder.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::inspection {
namespace {

using testing::PeBuilder;

class MemorySource final : public ByteSource {
public:
    explicit MemorySource(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {}
    std::uint64_t size() const override { return bytes_.size(); }
    Status read(std::uint64_t offset, void* dst, std::size_t length) const override {
        if (offset > bytes_.size() || length > bytes_.size() - offset)
            return makeError(ErrorCode::ParseError, Subsystem::Inspection, "truncated", "read past end");
        if (length) std::memcpy(dst, bytes_.data() + offset, length);
        return Ok();
    }

private:
    std::vector<std::uint8_t> bytes_;
};

Result<PeInfo> parse(const std::vector<std::uint8_t>& bytes, const PeLimits& limits = {}) {
    MemorySource src(bytes);
    return parsePe(src, limits);
}

PeBuilder basic(bool plus = true) {
    PeBuilder b;
    b.pe32plus = plus;
    b.machine = plus ? 0x8664 : 0x014C;
    b.imports = {{"KERNEL32.dll", {"CreateFileW", "ReadFile"}}, {"d3d11.dll", {"D3D11CreateDevice"}}, {"ordlib.dll", {"#12", "Named"}}};
    return b;
}

TEST(PeParserTest, ParsesPe32PlusImports) {
    const auto bytes = basic(true).build();
    auto r = parse(bytes);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    const PeInfo& pe = r.value();
    EXPECT_TRUE(pe.is64Bit);
    EXPECT_EQ(pe.machine, PeMachine::X64);
    EXPECT_EQ(pe.subsystem, 3);
    EXPECT_EQ(pe.fileSize, bytes.size());
    ASSERT_EQ(pe.imports.size(), 3u);
    EXPECT_EQ(pe.imports[0].name, "KERNEL32.dll");
    ASSERT_EQ(pe.imports[0].functions.size(), 2u);
    EXPECT_EQ(pe.imports[0].functions[0].name, "CreateFileW");
    EXPECT_EQ(pe.imports[1].name, "d3d11.dll");
    EXPECT_EQ(pe.imports[1].functions[0].name, "D3D11CreateDevice");
    ASSERT_EQ(pe.imports[2].functions.size(), 2u);
    EXPECT_FALSE(pe.imports[2].functions[0].ordinal ? false : true);
    EXPECT_EQ(*pe.imports[2].functions[0].ordinal, 12);
    EXPECT_TRUE(pe.imports[2].functions[0].name.empty());
    EXPECT_EQ(pe.imports[2].functions[1].name, "Named");
    EXPECT_TRUE(pe.notes.empty()) << pe.notes.front();
    EXPECT_EQ(pe.totalImportedFunctions(), 5u);
}

TEST(PeParserTest, ParsesPe32Imports) {
    auto r = parse(basic(false).build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_FALSE(r.value().is64Bit);
    EXPECT_EQ(r.value().machine, PeMachine::X86);
    ASSERT_EQ(r.value().imports.size(), 3u);
    EXPECT_EQ(r.value().imports[1].functions[0].name, "D3D11CreateDevice");
    EXPECT_EQ(*r.value().imports[2].functions[0].ordinal, 12);
}

TEST(PeParserTest, ThunkLocationsPointInsideTheFile) {
    const auto bytes = basic().build();
    auto r = parse(bytes);
    ASSERT_TRUE(r.ok());
    for (const auto& m : r.value().imports) {
        EXPECT_LT(m.descriptorFileOffset, bytes.size());
        for (const auto& f : m.functions) EXPECT_LT(f.thunkFileOffset, bytes.size());
    }
}

TEST(PeParserTest, DelayImportsAreSeparate) {
    PeBuilder b = basic();
    b.delayImports = {{"nvngx_dlss.dll", {"NVSDK_NGX_D3D12_Init"}}};
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    ASSERT_EQ(r.value().delayImports.size(), 1u);
    EXPECT_TRUE(r.value().delayImports[0].delayLoaded);
    EXPECT_EQ(r.value().delayImports[0].name, "nvngx_dlss.dll");
    EXPECT_EQ(r.value().delayImports[0].functions[0].name, "NVSDK_NGX_D3D12_Init");
    EXPECT_EQ(r.value().imports.size(), 3u);
}

TEST(PeParserTest, DirectoryPresenceFlagsAndOverlay) {
    PeBuilder b = basic();
    b.clrHeader = b.exportDirectory = b.tlsDirectory = b.debugDirectory = true;
    b.securityDirectorySize = 0x200;
    b.overlayBytes = 64;
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    const PeInfo& pe = r.value();
    EXPECT_TRUE(pe.isManaged);
    EXPECT_TRUE(pe.hasExports);
    EXPECT_TRUE(pe.hasTls);
    EXPECT_TRUE(pe.hasDebugDirectory);
    EXPECT_TRUE(pe.hasSecurityDirectory);
    EXPECT_EQ(pe.securityDirectorySize, 0x200u);
    EXPECT_EQ(pe.overlaySize, 0x200u + 64u);
}

TEST(PeParserTest, FlagsAbsentWhenDirectoriesAbsent) {
    auto r = parse(basic().build());
    ASSERT_TRUE(r.ok());
    EXPECT_FALSE(r.value().isManaged);
    EXPECT_FALSE(r.value().hasTls);
    EXPECT_FALSE(r.value().hasExports);
    EXPECT_FALSE(r.value().hasSecurityDirectory);
    EXPECT_EQ(r.value().overlaySize, 0u);
}

TEST(PeParserTest, ProtectorSectionNamesAreMarkers) {
    PeBuilder b = basic();
    b.extraSections = {"UPX0", ".vmp0", ".rdata2"};
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    ASSERT_EQ(r.value().protectorMarkers.size(), 2u);
    EXPECT_EQ(r.value().protectorMarkers[0].family, "UPX");
    EXPECT_EQ(r.value().protectorMarkers[1].family, "VMProtect");
}

TEST(PeParserTest, NotAPeIsUnsupportedFormat) {
    auto r = parse({'h', 'e', 'l', 'l', 'o'});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::UnsupportedFormat);
    auto e = parse({});
    ASSERT_FALSE(e.ok());
    std::vector<std::uint8_t> mz(0x200, 0);
    mz[0] = 'M';
    mz[1] = 'Z';
    mz[0x3C] = 0x80;
    auto m = parse(mz);   // MZ but no PE signature (a DOS program)
    ASSERT_FALSE(m.ok());
    EXPECT_EQ(m.error().code, ErrorCode::UnsupportedFormat);
}

TEST(PeParserTest, BadLfanewIsRejected) {
    for (std::uint32_t v : {0xFFFFFFFFu, 0x7FFFFFFFu, 0x10000000u, 0x00001000u}) {
        auto bytes = basic().build();
        std::memcpy(&bytes[0x3C], &v, 4);
        auto r = parse(bytes);
        ASSERT_FALSE(r.ok()) << v;
        EXPECT_TRUE(r.error().code == ErrorCode::ParseError || r.error().code == ErrorCode::UnsupportedFormat || r.error().code == ErrorCode::LimitExceeded) << v;
    }
}

TEST(PeParserTest, TruncationAtEveryHeaderByteNeverSucceedsOrCrashes) {
    const auto full = basic().build();
    const std::size_t headersEnd = 0x80 + 4 + 20 + 240 + 2 * 40;   // headers + 2 section headers
    ASSERT_GT(full.size(), headersEnd);
    for (std::size_t n = 0; n < headersEnd; ++n) {
        std::vector<std::uint8_t> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
        auto r = parse(cut);
        EXPECT_FALSE(r.ok()) << "prefix of " << n << " bytes parsed";
    }
}

TEST(PeParserTest, TruncationAnywhereAfterHeadersIsHandledGracefully) {
    const auto full = basic().build();
    for (std::size_t n = 0; n <= full.size(); n += 7) {
        std::vector<std::uint8_t> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(n));
        auto r = parse(cut);   // may succeed with notes or fail; must not crash or read out of range
        if (r.ok()) EXPECT_LE(r.value().fileSize, n);
    }
}

TEST(PeParserTest, SectionCountLimits) {
    PeBuilder b = basic();
    b.sectionCountOverride = 97;
    auto r97 = parse(b.build());
    ASSERT_FALSE(r97.ok());
    EXPECT_EQ(r97.error().code, ErrorCode::LimitExceeded);
    b.sectionCountOverride = 65535;
    auto rmax = parse(b.build());
    ASSERT_FALSE(rmax.ok());
    EXPECT_EQ(rmax.error().code, ErrorCode::LimitExceeded);
}

TEST(PeParserTest, ZeroSectionsYieldsNoImportsAndANote) {
    PeBuilder b = basic();
    b.sectionCountOverride = 0;
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_TRUE(r.value().imports.empty());
    EXPECT_FALSE(r.value().notes.empty());
}

TEST(PeParserTest, SectionCountBeyondFileIsTruncation) {
    PeBuilder b = basic();
    b.sectionCountOverride = 90;   // table would run past the headers into zero bytes, then past EOF only if file is small
    auto bytes = b.build();
    bytes.resize(0x80 + 4 + 20 + 240 + 5 * 40);
    auto r = parse(bytes);
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::ParseError);
}

TEST(PeParserTest, OptionalHeaderSizeMismatch) {
    PeBuilder b = basic();
    b.optionalHeaderSizeOverride = 40;   // smaller than the fixed PE32+ part
    auto r = parse(b.build());
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.error().code, ErrorCode::ParseError);

    PeBuilder wrongMagic = basic();
    wrongMagic.magicOverride = 0x1234;
    auto m = parse(wrongMagic.build());
    ASSERT_FALSE(m.ok());
    EXPECT_EQ(m.error().code, ErrorCode::UnsupportedFormat);
}

TEST(PeParserTest, ImportDirectoryOutsideSectionsGivesPartialEvidence) {
    PeBuilder b = basic();
    b.importDirectoryRvaOverride = 0x50000;
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_TRUE(r.value().imports.empty());
    EXPECT_FALSE(r.value().notes.empty());
}

TEST(PeParserTest, OverlongDllNameIsSkippedWithANote) {
    PeBuilder b = basic();
    b.unterminatedDllName = true;
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_FALSE(r.value().notes.empty());
    for (const auto& m : r.value().imports) EXPECT_LE(m.name.size(), 512u);
}

TEST(PeParserTest, NameAtEndOfFileWithoutTerminatorIsHandled) {
    PeBuilder b = basic();
    b.imports = {{"kernel32.dll", {"ExitProcess"}}};
    auto bytes = b.build();
    // Chop everything after the last 'e' of the only DLL name so no NUL follows it... then also cut its thunks' names.
    const std::string needle = "kernel32.dll";
    auto it = std::search(bytes.begin(), bytes.end(), needle.begin(), needle.end());
    ASSERT_NE(it, bytes.end());
    bytes.resize(static_cast<std::size_t>(it - bytes.begin()) + 12);
    auto r = parse(bytes);   // must not crash; either fails cleanly or reports a note
    if (r.ok()) EXPECT_TRUE(r.value().imports.empty() || !r.value().notes.empty());
}

TEST(PeParserTest, SizeOfImageAboveTwoGibIsFlagged) {
    PeBuilder b = basic();
    b.sizeOfImageOverride = 0x90000000u;
    auto r = parse(b.build());
    ASSERT_TRUE(r.ok());
    EXPECT_FALSE(r.value().sizeOfImagePlausible);
    EXPECT_FALSE(r.value().notes.empty());
}

TEST(PeParserTest, ImportDescriptorLimitIsEnforced) {
    PeBuilder b = basic();
    b.imports.clear();
    for (int i = 0; i < 30; ++i) b.imports.push_back({"lib" + std::to_string(i) + ".dll", {"F"}});
    PeLimits limits;
    limits.maxImportDescriptors = 10;
    auto r = parse(b.build(), limits);
    ASSERT_TRUE(r.ok()) << r.error().userMessage;
    EXPECT_LE(r.value().imports.size(), 10u);
    EXPECT_FALSE(r.value().notes.empty());
}

TEST(PeParserTest, RvaToFileOffsetRespectsSectionBounds) {
    auto r = parse(basic().build());
    ASSERT_TRUE(r.ok());
    const PeInfo& pe = r.value();
    EXPECT_TRUE(rvaToFileOffset(pe, 0x1000, 4).has_value());
    EXPECT_TRUE(rvaToFileOffset(pe, 0x10, 4).has_value());                // inside the headers
    EXPECT_FALSE(rvaToFileOffset(pe, 0x1000 + 0x200, 4).has_value());      // past .text's raw data, in the gap
    EXPECT_FALSE(rvaToFileOffset(pe, 0xFFFFFFF0u, 0x20).has_value());      // overflow
}

TEST(PeParserTest, ParsingIsDeterministic) {
    const auto bytes = basic().build();
    auto a = parse(bytes);
    auto b = parse(bytes);
    ASSERT_TRUE(a.ok() && b.ok());
    ASSERT_EQ(a.value().imports.size(), b.value().imports.size());
    for (std::size_t i = 0; i < a.value().imports.size(); ++i) {
        EXPECT_EQ(a.value().imports[i].name, b.value().imports[i].name);
        EXPECT_EQ(a.value().imports[i].functions.size(), b.value().imports[i].functions.size());
    }
}

}  // namespace
}  // namespace ludoris::inspection
