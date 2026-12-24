#pragma once
// What kind of build a program is, and which files hold the game's own code. Only looks; reads PE headers of files it
// lists. Unity's "*_BackUpThisFolder_ButDontShipItWithYourGame" folder is never read: nothing shows it matches the build.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::inspection::gamecode {

enum class CodeKind { UnityIl2cpp, UnityMono, DotNet, Native };

struct CodeLayout {
    CodeKind kind = CodeKind::Native;
    std::vector<std::filesystem::path> assemblies;   // UnityMono and DotNet, in the order to read them
    std::filesystem::path metadata, binary;          // UnityIl2cpp
    std::vector<std::string> notes;                  // game files left out, and why
    std::size_t leftOut = 0;                         // how many assemblies those are
};

inline constexpr std::size_t kMaxAssemblies = 12;
inline constexpr std::uint64_t kMaxAssemblyBytes = 64ull << 20;

// True for .NET, Mono and Unity's own assemblies: "mscorlib.dll", "System.Core.dll", "UnityEngine.CoreModule.dll".
bool isFrameworkAssembly(std::string_view fileName);

CodeLayout detectCodeLayout(const std::filesystem::path& exe);

const char* codeKindName(CodeKind kind);   // "unity_il2cpp", "unity_mono", "dotnet", "native"

}  // namespace ludoris::inspection::gamecode
