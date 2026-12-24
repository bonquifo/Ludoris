#include "code_layout.h"

#include "../../platform/text.h"
#include "../byte_source.h"
#include "../pe_parser.h"

#include <algorithm>
#include <cctype>

namespace ludoris::inspection::gamecode {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::uint64_t sizeOf(const fs::path& p) {
    std::error_code ec;
    const auto n = fs::file_size(p, ec);
    return ec ? 0 : n;
}

bool isManaged(const fs::path& p) {
    auto reader = BoundedFileReader::open(p);
    if (!reader) return false;
    auto pe = parsePe(*reader.value());
    return pe && pe.value().isManaged;
}

// The game's assemblies in Unity's Managed folder: Assembly-CSharp first, then the largest, at most twelve.
void listManaged(const fs::path& folder, CodeLayout& out) {
    struct Found {
        fs::path path;
        std::string name;
        std::uint64_t size;
    };
    std::vector<Found> found;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path& p = it->path();
        const std::string name = pathToUtf8(p.filename());
        if (lower(pathToUtf8(p.extension())) != ".dll" || isFrameworkAssembly(name) || !isFile(p)) continue;
        found.push_back({p, name, sizeOf(p)});
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        const bool ga = lower(a.name).rfind("assembly-csharp", 0) == 0, gb = lower(b.name).rfind("assembly-csharp", 0) == 0;
        if (ga != gb) return ga;
        return a.size != b.size ? a.size > b.size : a.name < b.name;
    });
    std::size_t tooLarge = 0, beyond = 0;
    for (const auto& f : found) {
        if (f.size > kMaxAssemblyBytes)
            ++tooLarge;
        else if (out.assemblies.size() == kMaxAssemblies)
            ++beyond;
        else
            out.assemblies.push_back(f.path);
    }
    out.leftOut = tooLarge + beyond;
    if (tooLarge) out.notes.push_back(std::to_string(tooLarge) + " game assemblies over 64 MB were not read.");
    if (beyond)
        out.notes.push_back(std::to_string(beyond) + " smaller game assemblies were not read (at most " +
                            std::to_string(kMaxAssemblies) + " are).");
}

}  // namespace

bool isFrameworkAssembly(std::string_view fileName) {
    std::string n = lower(fileName);
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".dll") == 0) n.resize(n.size() - 4);
    if (n == "mscorlib" || n == "netstandard" || n == "__generated") return true;
    for (const char* family : {"system", "unityengine"})
        if (n == family || n.rfind(std::string(family) + ".", 0) == 0) return true;
    for (const char* prefix : {"mono.", "microsoft.", "unity."})
        if (n.rfind(prefix, 0) == 0) return true;
    return false;
}

CodeLayout detectCodeLayout(const fs::path& exe) {
    CodeLayout out;
    const fs::path folder = exe.parent_path();
    const std::wstring stem = exe.stem().wstring();
    const fs::path data = folder / (stem + L"_Data");

    const fs::path binary = folder / L"GameAssembly.dll";
    const fs::path metadata = data / L"il2cpp_data" / L"Metadata" / L"global-metadata.dat";
    if (isFile(binary) && isFile(metadata)) {
        out.kind = CodeKind::UnityIl2cpp;
        out.binary = binary;
        out.metadata = metadata;
        return out;
    }
    std::error_code ec;
    if (fs::is_directory(data / L"Managed", ec)) {
        listManaged(data / L"Managed", out);
        if (!out.assemblies.empty()) {
            out.kind = CodeKind::UnityMono;
            return out;
        }
    }
    // A .NET program, or the native host of one beside its "<name>.dll".
    for (const fs::path& candidate : {exe, folder / (stem + L".dll")}) {
        if (!isFile(candidate) || sizeOf(candidate) > kMaxAssemblyBytes || !isManaged(candidate)) continue;
        out.kind = CodeKind::DotNet;
        out.assemblies.push_back(candidate);
        break;
    }
    return out;
}

const char* codeKindName(CodeKind kind) {
    switch (kind) {
        case CodeKind::UnityIl2cpp: return "unity_il2cpp";
        case CodeKind::UnityMono: return "unity_mono";
        case CodeKind::DotNet: return "dotnet";
        case CodeKind::Native: return "native";
    }
    return "native";
}

}  // namespace ludoris::inspection::gamecode
