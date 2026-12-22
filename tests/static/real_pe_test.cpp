// Parses real Windows system binaries (read-only) and cross-checks the import tables against `dumpbin /imports`
// when the MSVC tools are on PATH. Labelled `static_real` through the test name filter in tests/static/CMakeLists.txt.
#include "../../src/inspection/byte_source.h"
#include "../../src/inspection/pe_parser.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <sstream>

namespace ludoris::inspection {
namespace {

std::filesystem::path systemFile(const wchar_t* name) {
    wchar_t buf[MAX_PATH];
    const UINT n = GetSystemDirectoryW(buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, n)) / name;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<std::string> runCapture(const std::string& cmd) {
    FILE* p = _popen(cmd.c_str(), "r");
    if (!p) return std::nullopt;
    std::string out;
    char buf[4096];
    while (fgets(buf, sizeof buf, p)) out += buf;
    const int rc = _pclose(p);
    if (rc != 0) return std::nullopt;
    return out;
}

// DLL names listed under "Section contains the following imports:" (excluding delay-load sections).
std::set<std::string> dumpbinImportDlls(const std::string& text, bool delay) {
    std::set<std::string> out;
    std::istringstream in(text);
    std::string line;
    bool inSection = false;
    const std::string header = delay ? "Section contains the following delay load imports:" : "Section contains the following imports:";
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.find("Section contains the following") != std::string::npos) {
            inSection = line.find(header) != std::string::npos;
            continue;
        }
        if (!inSection) continue;
        if (line.rfind("    ", 0) == 0 && line.size() > 4 && line[4] != ' ' && line.find(' ', 4) == std::string::npos && line.find('.') != std::string::npos)
            out.insert(lower(line.substr(4)));
    }
    return out;
}

void checkAgainstDumpbin(const std::filesystem::path& file) {
    auto reader = BoundedFileReader::open(file);
    ASSERT_TRUE(reader.ok()) << reader.error().userMessage;
    auto pe = parsePe(*reader.value());
    ASSERT_TRUE(pe.ok()) << pe.error().userMessage;
    EXPECT_TRUE(pe.value().is64Bit);
    EXPECT_EQ(pe.value().machine, PeMachine::X64);
    EXPECT_FALSE(pe.value().imports.empty());

    auto dump = runCapture("dumpbin /nologo /imports \"" + file.string() + "\" 2>nul");
    if (!dump) GTEST_SKIP() << "dumpbin is not on PATH";
    std::set<std::string> ours, oursDelay;
    for (const auto& m : pe.value().imports) ours.insert(lower(m.name));
    for (const auto& m : pe.value().delayImports) oursDelay.insert(lower(m.name));
    EXPECT_EQ(ours, dumpbinImportDlls(*dump, false)) << file.string();
    EXPECT_EQ(oursDelay, dumpbinImportDlls(*dump, true)) << file.string();
}

TEST(RealPeTest, NotepadImportsMatchDumpbin) { checkAgainstDumpbin(systemFile(L"notepad.exe")); }
TEST(RealPeTest, CmdImportsMatchDumpbin) { checkAgainstDumpbin(systemFile(L"cmd.exe")); }
TEST(RealPeTest, Kernel32ImportsMatchDumpbin) { checkAgainstDumpbin(systemFile(L"kernel32.dll")); }
TEST(RealPeTest, CompiledGfxFixtureImportsMatchDumpbinAndExpectedApis) {
    const std::filesystem::path fx = LUDORIS_FX_GFX;
    checkAgainstDumpbin(fx);
    auto reader = BoundedFileReader::open(fx);
    ASSERT_TRUE(reader.ok());
    auto pe = parsePe(*reader.value());
    ASSERT_TRUE(pe.ok());
    std::set<std::string> dlls, fns;
    std::optional<std::uint16_t> d3d12Ordinal;
    for (const auto& m : pe.value().imports) {
        dlls.insert(lower(m.name));
        for (const auto& f : m.functions) {
            fns.insert(f.name);
            if (lower(m.name) == "d3d12.dll" && f.ordinal) d3d12Ordinal = f.ordinal;
        }
    }
    // The Windows SDK import library binds D3D12CreateDevice by ordinal (101); dumpbin shows the same.
    ASSERT_TRUE(d3d12Ordinal.has_value());
    EXPECT_EQ(*d3d12Ordinal, 101);
    EXPECT_TRUE(dlls.count("d3d12.dll"));
    EXPECT_TRUE(dlls.count("dxgi.dll"));
    for (const char* api : {"CreateDXGIFactory1", "HeapAlloc", "VirtualAlloc", "ReadFile", "CreateFile2", "AcquireSRWLockExclusive", "WaitForSingleObject"})
        EXPECT_TRUE(fns.count(api)) << api;
}

TEST(RealPeTest, CompiledDelayFixtureReportsDelayImports) {
    const std::filesystem::path fx = LUDORIS_FX_DELAY;
    checkAgainstDumpbin(fx);
    auto reader = BoundedFileReader::open(fx);
    ASSERT_TRUE(reader.ok());
    auto pe = parsePe(*reader.value());
    ASSERT_TRUE(pe.ok());
    std::set<std::string> delayed;
    for (const auto& m : pe.value().delayImports) delayed.insert(lower(m.name));
    EXPECT_TRUE(delayed.count("d3d11.dll"));
    EXPECT_TRUE(delayed.count("dxgi.dll"));
    for (const auto& m : pe.value().imports) {
        EXPECT_NE(lower(m.name), "d3d11.dll");
        EXPECT_NE(lower(m.name), "dxgi.dll");
    }
}

TEST(RealPeTest, D3d11DllHasExportsAndNoManagedHeader) {
    auto reader = BoundedFileReader::open(systemFile(L"d3d11.dll"));
    ASSERT_TRUE(reader.ok());
    auto pe = parsePe(*reader.value());
    ASSERT_TRUE(pe.ok());
    EXPECT_TRUE(pe.value().isDll);
    EXPECT_TRUE(pe.value().hasExports);
    EXPECT_GT(pe.value().exportFunctionCount, 0u);
    EXPECT_FALSE(pe.value().isManaged);
}

}  // namespace
}  // namespace ludoris::inspection
