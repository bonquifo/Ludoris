#include "engine_facts.h"

#include "../../platform/text.h"
#include "../byte_source.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <regex>

namespace ludoris::inspection::engine {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kLongest = 64;                       // no stored value is longer
constexpr std::uint64_t kMaxScan = 600ull * 1024 * 1024;   // of one program or metadata file
constexpr int kMaxEntries = 100'000;                       // of one folder walk
constexpr std::uint64_t kMaxIndex = 64ull * 1024 * 1024;   // of one archive index

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
bool isFolder(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string nameOf(const fs::path& p) { return pathToUtf8(p.filename()); }

std::string cut(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    if (s.size() > kLongest) s.resize(kLongest);
    return s;
}

// The first `limit` bytes of a file, empty when it cannot be read.
std::string head(const fs::path& file, std::size_t limit) {
    auto reader = BoundedFileReader::open(file);
    if (!reader) return {};
    const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(reader.value()->size(), limit));
    std::string out(size, '\0');
    if (size == 0 || !reader.value()->read(0, out.data(), size)) return {};
    return out;
}

// Calls `found` with each place `needle` occurs and the bytes after it, over at most kMaxScan bytes of the file.
void search(const fs::path& file, const std::vector<std::string>& needles, const std::function<void(std::size_t, const char*, std::size_t)>& found,
            std::stop_token stop) {
    constexpr std::size_t kChunk = 4 * 1024 * 1024, kOverlap = 512;
    auto reader = BoundedFileReader::open(file);
    if (!reader) return;
    const std::uint64_t size = std::min(reader.value()->size(), kMaxScan);
    std::vector<char> buffer(kChunk + kOverlap);
    for (std::uint64_t at = 0; at < size && !stop.stop_requested(); at += kChunk) {
        const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(kChunk + kOverlap, size - at));
        if (!reader.value()->read(at, buffer.data(), wanted)) return;
        for (std::size_t n = 0; n < needles.size(); ++n) {
            const std::boyer_moore_horspool_searcher searcher(needles[n].begin(), needles[n].end());
            auto from = buffer.begin();
            const auto end = buffer.begin() + static_cast<std::ptrdiff_t>(wanted);
            while (true) {
                const auto hit = std::search(from, end, searcher);
                if (hit == end) break;
                const auto offset = static_cast<std::size_t>(hit - buffer.begin());
                // A match that starts in the overlap belongs to the next chunk.
                if (offset < kChunk) {
                    const std::size_t after = offset + needles[n].size();
                    found(n, buffer.data() + after, wanted - std::min(after, wanted));
                }
                from = hit + 1;
            }
        }
    }
}

std::string wide(const std::string& ascii) {
    std::string out;
    for (const char c : ascii) {
        out.push_back(c);
        out.push_back('\0');
    }
    return out;
}

// The run of characters allowed by `allowed` at the start of `text`, `step` bytes per character.
std::string word(const char* text, std::size_t length, std::size_t step, bool (*allowed)(char)) {
    std::string out;
    for (std::size_t i = 0; i + step <= length && out.size() < kLongest; i += step) {
        if (step == 2 && text[i + 1] != '\0') break;
        if (!allowed(text[i])) break;
        out.push_back(text[i]);
    }
    return out;
}
bool versionChar(char c) { return (c >= '0' && c <= '9') || c == '.'; }
bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

void add(EngineFacts& out, const std::string& id, const std::string& area, const std::string& value, const std::string& sentence,
         const std::string& how, bool observed = true) {
    if (!out.find(id)) out.facts.push_back({id, area, cut(value), sentence, how, observed});
}

// Every file under `folder`, bounded, with its path relative to it.
void walk(const fs::path& folder, int maxDepth, const std::function<void(const std::string&, std::uint64_t)>& file, std::stop_token stop) {
    std::error_code ec;
    int seen = 0;
    auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator() && seen < kMaxEntries && !stop.stop_requested(); it.increment(ec), ++seen) {
        if (it.depth() >= maxDepth) it.disable_recursion_pending();
        std::error_code inner;
        if (!it->is_regular_file(inner)) continue;
        const auto size = it->file_size(inner);
        file(pathToUtf8(fs::relative(it->path(), folder, inner)), inner ? 0 : size);
    }
}

std::string megabytes(std::uint64_t bytes) {
    const std::uint64_t mb = bytes / (1024 * 1024);
    return mb >= 1024 ? std::to_string(mb / 1024) + "." + std::to_string((mb % 1024) * 10 / 1024) + " GB" : std::to_string(mb) + " MB";
}

// ---- Unity -----------------------------------------------------------------------------------------------------------------------

struct Package {
    const char* id;
    const char* area;
    const char* value;
    const char* sentence;
    std::vector<const char*> assemblies;
};

// Assembly names as Unity's package documentation and the packages' public sources give them.
const std::vector<Package>& unityPackages() {
    static const std::vector<Package> list = {
        {"render_pipeline", "rendering", "Universal", "It renders with Unity's Universal Render Pipeline.",
         {"Unity.RenderPipelines.Universal.Runtime"}},
        {"render_pipeline", "rendering", "High Definition", "It renders with Unity's High Definition Render Pipeline.",
         {"Unity.RenderPipelines.HighDefinition.Runtime"}},
        {"vfx_graph", "rendering", "VFX Graph", "Effects are made with Unity's Visual Effect Graph, which runs on the graphics card.",
         {"Unity.VisualEffectGraph.Runtime"}},
        {"entities", "scripting", "Entities", "It uses Unity's Entities (data-oriented code that can use many processors).", {"Unity.Entities"}},
        {"addressables", "loading", "Addressables", "Content is loaded through Unity's Addressables.", {"Unity.Addressables"}},
        {"input_system", "libraries", "Input System", "It uses Unity's Input System.", {"Unity.InputSystem"}},
        {"cinemachine", "libraries", "Cinemachine", "It uses Cinemachine cameras.", {"Unity.Cinemachine", "Cinemachine"}},
        {"netcode", "libraries", "Netcode for GameObjects", "Networking uses Unity's Netcode.", {"Unity.Netcode.Runtime"}},
        {"netcode", "libraries", "Mirror", "Networking uses Mirror.", {"Mirror"}},
        {"netcode", "libraries", "FishNet", "Networking uses FishNet.", {"FishNet.Runtime"}},
        {"netcode", "libraries", "Photon", "Networking uses Photon.", {"PhotonUnityNetworking", "PhotonRealtime"}},
        {"audio_middleware", "libraries", "FMOD", "Sound goes through FMOD.", {"FMODUnity"}},
        {"audio_middleware", "libraries", "Wwise", "Sound goes through Wwise.", {"AK.Wwise.Unity.API"}},
        {"timeline", "libraries", "Timeline", "It uses Unity's Timeline for cut scenes and sequences.", {"Unity.Timeline"}},
        {"steamworks", "libraries", "Steamworks.NET", "It talks to Steam through Steamworks.NET.", {"com.rlabrecque.steamworks.net"}},
    };
    return list;
}

void unityBootConfig(const fs::path& data, EngineFacts& out) {
    const std::string text = head(data / "boot.config", 16 * 1024);
    if (text.empty()) return;
    std::map<std::string, std::string> keys;
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        if (const auto eq = line.find('='); eq != std::string::npos) keys[cut(line.substr(0, eq))] = cut(line.substr(eq + 1));
        start = end + 1;
    }
    const std::string how = "boot.config in the game's data folder";
    const auto on = [&](const char* key) { return keys.count(key) && keys[key] == "1"; };
    if (keys.count("gfx-enable-gfx-jobs"))
        add(out, "graphics_jobs", "rendering", on("gfx-enable-gfx-jobs") ? "on" : "off",
            on("gfx-enable-gfx-jobs") ? "Graphics jobs are on: rendering work is spread over several processor threads."
                                      : "Graphics jobs are off: one render thread prepares the frames.", how);
    if (on("gfx-enable-native-gfx-jobs"))
        add(out, "native_graphics_jobs", "rendering", "on", "Native graphics jobs are on.", how);
    if (keys.count("gc-max-time-slice") && !keys["gc-max-time-slice"].empty())
        add(out, "garbage_collection", "scripting", keys["gc-max-time-slice"] + " ms",
            "Garbage collection is incremental, in slices of " + keys["gc-max-time-slice"] + " ms.", how);
    if (on("hdr-display-enabled")) add(out, "hdr", "rendering", "on", "HDR output is enabled.", how);
    if (on("vr-enabled")) add(out, "vr", "rendering", "on", "Virtual reality support is enabled.", how);
    bool development = on("wait-for-native-debugger");
    for (const auto& [key, v] : keys) development = development || key.rfind("player-connection-", 0) == 0;
    if (development)
        add(out, "development_build", "build", "yes", "It is a development build, which runs slower than a release build.", how, false);
}

void readUnity(const fs::path& program, const fs::path& data, EngineFacts& out, std::stop_token stop) {
    out.engine = "unity";
    // The engine version, from the header of the game's first data file.
    for (const char* file : {"globalgamemanagers", "data.unity3d"}) {
        const std::string header = head(data / file, 64 * 1024);
        static const std::regex version(R"((5|20\d\d|6000)\.\d{1,2}\.\d{1,3}[abfp]\d{1,3})");
        std::smatch match;
        if (std::regex_search(header, match, version)) {
            add(out, "editor_version", "build", match.str(), "Made with Unity " + match.str() + ".", "the header of " + std::string(file));
            break;
        }
    }
    const fs::path metadata = data / "il2cpp_data" / "Metadata" / "global-metadata.dat";
    const fs::path managed = data / "Managed";
    bool il2cpp = isFile(program.parent_path() / "GameAssembly.dll") || isFile(metadata);
    if (il2cpp) {
        const std::string header = head(metadata, 8);
        std::uint32_t magic = 0;
        std::int32_t version = 0;
        if (header.size() == 8) {
            std::memcpy(&magic, header.data(), 4);
            std::memcpy(&version, header.data() + 4, 4);
        }
        if (magic == 0xFAB11BAF)
            add(out, "scripting", "scripting", "IL2CPP", "Its scripts are compiled to native code (IL2CPP).",
                "GameAssembly.dll and global-metadata.dat version " + std::to_string(version));
        else
            add(out, "scripting", "scripting", "IL2CPP", "Its scripts are compiled to native code (IL2CPP); the script names are encrypted "
                "or obfuscated.", "global-metadata.dat does not start as usual", false);
    } else if (isFolder(managed)) {
        add(out, "scripting", "scripting", "Mono", "Its scripts run on Mono, compiled as the game plays.", "the Managed folder");
    }
    unityBootConfig(data, out);

    const std::string info = head(data / "app.info", 512);
    if (!info.empty()) {
        const auto first = info.find('\n');
        out.company = cut(info.substr(0, first));
        if (first != std::string::npos) out.product = cut(info.substr(first + 1, info.find('\n', first + 1) - first - 1));
    }

    // Packages, by exact assembly name: files under Mono, names in the metadata under IL2CPP.
    const auto& packages = unityPackages();
    std::vector<bool> present(packages.size(), false);
    if (il2cpp) {
        std::vector<std::string> needles;
        std::vector<std::size_t> owner;
        for (std::size_t i = 0; i < packages.size(); ++i)
            for (const char* assembly : packages[i].assemblies) {
                needles.push_back(std::string(1, '\0') + assembly + ".dll" + std::string(1, '\0'));
                owner.push_back(i);
            }
        search(metadata, needles, [&](std::size_t n, const char*, std::size_t) { present[owner[n]] = true; }, stop);
    } else {
        for (std::size_t i = 0; i < packages.size(); ++i)
            for (const char* assembly : packages[i].assemblies)
                present[i] = present[i] || isFile(managed / (std::string(assembly) + ".dll"));
    }
    const std::string how = il2cpp ? "assembly names in global-metadata.dat" : "assemblies in the Managed folder";
    for (std::size_t i = 0; i < packages.size(); ++i)
        if (present[i]) add(out, packages[i].id, packages[i].area, packages[i].value, packages[i].sentence, how);
    if (!out.find("render_pipeline") && out.find("scripting"))
        add(out, "render_pipeline", "rendering", "Built-in", "It renders with Unity's built-in pipeline.",
            "neither the Universal nor the High Definition pipeline is among its " + how, false);

    // How the content is packed, which bears on loading.
    int shared = 0, assets = 0, bundles = 0, burst = 0;
    std::uint64_t packed = 0, streaming = 0;
    walk(data, 6, [&](const std::string& relative, std::uint64_t size) {
        const std::string name = lower(nameOf(pathFromUtf8(relative)));
        const std::string where = lower(relative);
        if (where.rfind("streamingassets", 0) == 0) streaming += size;
        if (name.rfind("sharedassets", 0) == 0 && name.ends_with(".assets")) { ++shared; packed += size; }
        else if (name.ends_with(".assets")) { ++assets; packed += size; }
        else if (name.ends_with(".bundle")) { ++bundles; packed += size; }
        if (name == "lib_burst_generated.dll") ++burst;
    }, stop);
    if (shared + assets + bundles > 0)
        add(out, "content_packing", "loading", std::to_string(shared + assets + bundles) + " files, " + megabytes(packed),
            "Content is packed into " + std::to_string(shared + assets + bundles) + " asset files (" + megabytes(packed) + ").",
            "the data folder");
    if (streaming > 0)
        add(out, "streaming_assets", "loading", megabytes(streaming), megabytes(streaming) + " is kept in StreamingAssets and read while you play.",
            "the StreamingAssets folder");
    if (isFolder(data / "StreamingAssets" / "aa"))
        add(out, "addressables", "loading", "Addressables", "Content is loaded through Unity's Addressables.", "StreamingAssets\\aa");
    if (burst > 0 || isFile(program.parent_path() / "lib_burst_generated.dll"))
        add(out, "burst", "scripting", "Burst", "Parts of it are compiled by Burst for speed.", "lib_burst_generated.dll");
}

// ---- Unreal ----------------------------------------------------------------------------------------------------------------------

struct ModuleName {
    const char* module;
    const char* id;
    const char* area;
    const char* value;
    const char* sentence;
};

// Module names from Unreal's public documentation and source (each is registered as /Script/<Module>).
const std::vector<ModuleName>& unrealModules() {
    static const std::vector<ModuleName> list = {
        {"Niagara", "module.niagara", "rendering", "Niagara", "Effects use Niagara, which can simulate on the graphics card."},
        {"ChaosSolverEngine", "module.chaos", "libraries", "Chaos", "Physics uses Chaos."},
        {"GeometryCollectionEngine", "module.chaos", "libraries", "Chaos", "Physics uses Chaos."},
        {"Landscape", "module.landscape", "rendering", "Landscape", "It has Unreal landscape terrain."},
        {"Foliage", "module.foliage", "rendering", "Foliage", "It draws instanced foliage."},
        {"Water", "module.water", "rendering", "Water", "It uses Unreal's water system."},
        {"PCG", "module.pcg", "loading", "PCG", "Parts of its world are generated by rules (PCG)."},
        {"StateTreeModule", "module.statetree", "scripting", "StateTree", "Behaviour uses StateTree."},
        {"GameplayAbilities", "module.abilities", "scripting", "Gameplay Ability System", "Abilities use the Gameplay Ability System."},
        {"EnhancedInput", "module.input", "libraries", "Enhanced Input", "It uses Enhanced Input."},
        {"CommonUI", "module.commonui", "libraries", "Common UI", "Its menus use Common UI."},
        {"MetasoundEngine", "module.metasound", "libraries", "MetaSounds", "Sound uses MetaSounds."},
        {"AkAudio", "module.wwise", "libraries", "Wwise", "Sound goes through Wwise."},
        {"FMODStudio", "module.fmod", "libraries", "FMOD", "Sound goes through FMOD."},
        {"BinkMediaPlayer", "module.bink", "libraries", "Bink", "Videos are played with Bink."},
        {"OnlineSubsystemSteam", "module.steam", "libraries", "Steam online", "Online features use Steam."},
        {"OnlineSubsystemEOS", "module.eos", "libraries", "Epic Online Services", "Online features use Epic Online Services."},
        {"SocketSubsystemEOS", "module.eos", "libraries", "Epic Online Services", "Online features use Epic Online Services."},
        {"DLSS", "module.dlss", "rendering", "DLSS", "NVIDIA DLSS is built in."},
        {"DLSSBlueprint", "module.dlss", "rendering", "DLSS", "NVIDIA DLSS is built in."},
        {"StreamlineBlueprint", "module.streamline", "rendering", "Streamline", "NVIDIA Streamline (frame generation, Reflex) is built in."},
        {"FFXFSR3Settings", "module.fsr", "rendering", "FSR 3", "AMD FSR 3 is built in."},
        {"XeSSPlugin", "module.xess", "rendering", "XeSS", "Intel XeSS is built in."},
    };
    return list;
}

// The program that runs the game, when the one the player chose only starts it.
std::optional<fs::path> shippingProgram(const fs::path& project) {
    std::error_code ec;
    std::optional<fs::path> any;
    for (auto it = fs::directory_iterator(project / "Binaries" / "Win64", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = lower(nameOf(it->path()));
        if (!name.ends_with(".exe") || name.find("crash") != std::string::npos) continue;
        if (name.find("-shipping") != std::string::npos || name.find("-test") != std::string::npos) return it->path();
        if (!any) any = it->path();
    }
    return any;
}

std::uint32_t u32At(const std::string& s, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4 <= s.size()) std::memcpy(&v, s.data() + at, 4);
    return v;
}
std::uint64_t u64At(const std::string& s, std::size_t at) {
    std::uint64_t v = 0;
    if (at + 8 <= s.size()) std::memcpy(&v, s.data() + at, 8);
    return v;
}

struct PakFooter {
    std::uint32_t version = 0;
    bool indexEncrypted = false;
    bool keyNamed = false;              // an encryption key id is given; the id itself is never kept
    std::uint64_t indexOffset = 0;
    std::uint64_t size = 0;             // of the footer
    std::vector<std::string> compression;
};

// The footer at the end of a .pak, whose length depends on its version. Public format, as documented by the open
// readers repak (https://github.com/trumank/repak) and, for .utoc headers, retoc (https://github.com/trumank/retoc).
std::optional<PakFooter> pakFooter(const fs::path& file) {
    auto reader = BoundedFileReader::open(file);
    if (!reader) return std::nullopt;
    const std::uint64_t total = reader.value()->size();
    struct Layout {
        std::size_t length, magic, names;
    };
    // length, offset of the magic number, how many 32-byte compression names end it
    static constexpr Layout kLayouts[] = {{44, 0, 0},  {45, 1, 0},  {61, 17, 0},  {189, 17, 4},
                                          {221, 17, 5}, {222, 17, 5}};
    for (const auto& layout : kLayouts) {
        if (total < layout.length) continue;
        std::string bytes(layout.length, '\0');
        if (!reader.value()->read(total - layout.length, bytes.data(), layout.length)) continue;
        if (u32At(bytes, layout.magic) != 0x5A6F12E1) continue;
        PakFooter out;
        out.version = u32At(bytes, layout.magic + 4);
        const bool fits = layout.length == 44   ? out.version >= 1 && out.version <= 3
                          : layout.length == 45 ? out.version >= 4 && out.version <= 6
                          : layout.length == 61 ? out.version == 7
                          : layout.length == 189 ? out.version == 8
                          : layout.length == 222 ? out.version == 9
                                                 : out.version == 8 || out.version == 10 || out.version == 11;
        if (!fits) continue;
        out.size = layout.length;
        out.indexOffset = u64At(bytes, layout.magic + 8);
        if (layout.magic >= 1) out.indexEncrypted = bytes[layout.magic - 1] != 0;
        if (layout.magic == 17) out.keyNamed = bytes.substr(0, 16) != std::string(16, '\0');
        for (std::size_t i = 0; i < layout.names; ++i) {
            const std::string name = bytes.substr(layout.length - 32 * (layout.names - i), 32);
            const std::string trimmed = name.substr(0, name.find('\0'));
            if (trimmed == "Zlib" || trimmed == "Gzip" || trimmed == "Oodle" || trimmed == "Zstd" || trimmed == "LZ4")
                out.compression.push_back(trimmed);
        }
        return out;
    }
    return std::nullopt;
}

struct Containers {
    int paks = 0, encryptedPaks = 0, tocs = 0, encryptedTocs = 0, unreadable = 0;
    std::uint64_t bytes = 0, entries = 0;
    bool keyNamed = false, ioStoreCompressed = false, signedToc = false;
    std::uint32_t pakVersion = 0;
    std::vector<std::string> compression;
    std::int64_t maps = 0, shaderLibraries = 0, soundBanks = 0, videos = 0;
    bool counted = false;                 // at least one index could be read
};

// Kinds of content in an archive index that is not encrypted: how many of each, never a name.
void countKinds(const fs::path& file, const PakFooter& footer, Containers& out) {
    auto reader = BoundedFileReader::open(file);
    if (!reader || footer.indexEncrypted) return;
    const std::uint64_t end = reader.value()->size() - footer.size;
    if (footer.indexOffset >= end || end - footer.indexOffset > kMaxIndex) return;
    std::string index(static_cast<std::size_t>(end - footer.indexOffset), '\0');
    for (std::size_t at = 0; at < index.size(); at += kMaxSingleRead)
        if (!reader.value()->read(footer.indexOffset + at, index.data() + at, std::min<std::size_t>(kMaxSingleRead, index.size() - at))) return;
    const auto count = [&](const char* extension) {
        const std::string needle = std::string(extension) + std::string(1, '\0');
        std::int64_t n = 0;
        for (auto at = index.find(needle); at != std::string::npos; at = index.find(needle, at + 1)) ++n;
        return n;
    };
    out.maps += count(".umap");
    out.shaderLibraries += count(".ushaderbytecode");
    out.soundBanks += count(".bnk") + count(".wem");
    out.videos += count(".bk2") + count(".mp4");
    out.counted = true;
}

Containers containersIn(const fs::path& paks, std::stop_token stop) {
    Containers out;
    std::error_code ec;
    int seen = 0;
    for (auto it = fs::directory_iterator(paks, ec); !ec && it != fs::directory_iterator() && seen < 500 && !stop.stop_requested();
         it.increment(ec), ++seen) {
        std::error_code inner;
        if (!it->is_regular_file(inner)) continue;
        const std::string name = lower(nameOf(it->path()));
        const auto size = it->file_size(inner);
        if (name.ends_with(".ucas") || name.ends_with(".pak")) out.bytes += inner ? 0 : size;
        if (name.ends_with(".pak")) {
            const auto footer = pakFooter(it->path());
            if (!footer) { ++out.unreadable; continue; }
            ++out.paks;
            out.pakVersion = std::max(out.pakVersion, footer->version);
            if (footer->indexEncrypted) ++out.encryptedPaks;
            out.keyNamed = out.keyNamed || footer->keyNamed;
            for (const auto& c : footer->compression)
                if (std::find(out.compression.begin(), out.compression.end(), c) == out.compression.end()) out.compression.push_back(c);
            countKinds(it->path(), *footer, out);
        } else if (name.ends_with(".utoc")) {
            const std::string header = head(it->path(), 144);
            if (header.size() < 144 || header.compare(0, 16, "-==--==--==--==-") != 0) { ++out.unreadable; continue; }
            ++out.tocs;
            out.entries += u32At(header, 24);
            const auto flags = static_cast<unsigned char>(header[80]);
            out.ioStoreCompressed = out.ioStoreCompressed || (flags & 1) != 0;
            if (flags & 2) ++out.encryptedTocs;
            out.signedToc = out.signedToc || (flags & 4) != 0;
            out.keyNamed = out.keyNamed || header.substr(64, 16) != std::string(16, '\0');
        }
    }
    return out;
}

void describeContainers(const Containers& c, EngineFacts& out) {
    if (c.paks + c.tocs == 0) return;
    const std::string how = "the headers of the archives in Content\\Paks";
    std::string what = std::to_string(c.paks) + (c.paks == 1 ? " .pak" : " .pak files");
    if (c.tocs > 0) what += " and " + std::to_string(c.tocs) + (c.tocs == 1 ? " IoStore container" : " IoStore containers");
    add(out, "containers", "loading", what + ", " + megabytes(c.bytes), "Content is in " + what + " (" + megabytes(c.bytes) + ").", how);
    const bool encrypted = c.encryptedPaks + c.encryptedTocs > 0;
    add(out, "containers_encrypted", "loading", encrypted ? "encrypted" : "not encrypted",
        encrypted ? "The archives are encrypted, so what is in them cannot be listed." : "The archives are not encrypted.", how);
    if (!c.compression.empty()) {
        std::string list;
        for (const auto& name : c.compression) list += (list.empty() ? "" : ", ") + name;
        add(out, "compression", "loading", list, "Content is compressed with " + list + ", which the processor unpacks while loading.", how);
    } else if (c.tocs > 0 && c.ioStoreCompressed) {
        add(out, "compression", "loading", "compressed", "Content is compressed, which the processor unpacks while loading.", how);
    }
    if (c.tocs > 0) add(out, "iostore", "loading", "IoStore", "It streams content through Unreal's IoStore.", how);
    if (c.counted && c.maps > 0)
        add(out, "maps", "loading", std::to_string(c.maps), "The readable archives hold " + std::to_string(c.maps) + " maps.", how);
    if (c.counted && c.shaderLibraries > 0)
        add(out, "shader_libraries", "rendering", std::to_string(c.shaderLibraries),
            "Compiled shader libraries ship with the game, which lowers shader compiling during play.", how);
}

void readUnrealProgram(const fs::path& program, EngineFacts& out, std::stop_token stop) {
    const std::vector<std::string> needles = {"++UE4+Release-", "++UE5+Release-", wide("++UE4+Release-"), wide("++UE5+Release-"),
                                              "/Script/", wide("/Script/")};
    std::map<std::string, const ModuleName*> modules;
    for (const auto& m : unrealModules()) modules[m.module] = &m;
    std::vector<const ModuleName*> found;
    std::string version;
    bool anyScript = false;
    search(program, needles, [&](std::size_t n, const char* after, std::size_t length) {
        const std::size_t step = n == 2 || n == 3 || n == 5 ? 2 : 1;
        if (n < 4) {
            const std::string digits = word(after, length, step, versionChar);
            if (version.empty() && !digits.empty()) version = std::string(n == 0 || n == 2 ? "4" : "5") + "|" + digits;
            return;
        }
        const auto found_ = modules.find(word(after, length, step, nameChar));
        anyScript = true;
        if (found_ != modules.end() && std::find(found.begin(), found.end(), found_->second) == found.end()) found.push_back(found_->second);
    }, stop);
    if (!version.empty()) {
        const std::string number = version.substr(2);
        add(out, "version", "build", number, "Made with Unreal Engine " + number + ".", "the release name inside the program");
    }
    std::sort(found.begin(), found.end(), [](const ModuleName* a, const ModuleName* b) { return std::strcmp(a->id, b->id) < 0; });
    for (const auto* m : found) add(out, m->id, m->area, m->value, m->sentence, "module names compiled into the program");
    if (!anyScript && !stop.stop_requested())
        add(out, "modules_unreadable", "build", "not readable",
            "The program's module names cannot be read, probably because its data is stored encrypted.", "no module names found", false);
}

void readUnreal(const fs::path& program, const fs::path& project, EngineFacts& out, std::stop_token stop) {
    out.engine = "unreal";
    out.project = cut(nameOf(project));
    std::error_code ec;
    const bool chosenIsGame = fs::equivalent(program.parent_path(), project / "Binaries" / "Win64", ec);
    const fs::path game = chosenIsGame ? program : shippingProgram(project).value_or(program);
    const std::string stem = lower(pathToUtf8(game.stem()));
    // Only a name that says so: games rename their shipping programs, so a plain name says nothing about the build.
    const std::string kind = stem.ends_with("-shipping") ? "Shipping" : stem.ends_with("-test") ? "Test"
                             : stem.ends_with("-debug") || stem.ends_with("-debuggame") ? "Debug" : "";
    if (!kind.empty())
        add(out, "build_type", "build", kind,
            kind == "Shipping" ? "It is a shipping build, the fastest kind." : "It is a " + kind + " build, which runs slower than a shipping build.",
            "the program's name", kind != "Debug");
    readUnrealProgram(game, out, stop);
    describeContainers(containersIn(project / "Content" / "Paks", stop), out);
    int pipelineCaches = 0;
    walk(project / "Content", 4, [&](const std::string& relative, std::uint64_t) {
        if (lower(relative).ends_with(".upipelinecache")) ++pipelineCaches;
    }, stop);
    if (pipelineCaches > 0)
        add(out, "pipeline_cache", "rendering", std::to_string(pipelineCaches),
            "It ships a pipeline cache, so most shaders can be prepared before they are needed.", "the game's Content folder");
}

}  // namespace

const EngineFact* EngineFacts::find(const std::string& id) const {
    for (const auto& f : facts)
        if (f.id == id) return &f;
    return nullptr;
}

std::optional<fs::path> unityDataFolder(const fs::path& program) {
    const fs::path data = program.parent_path() / (program.stem().native() + L"_Data");
    if (!isFolder(data)) return std::nullopt;
    if (isFile(program.parent_path() / "UnityPlayer.dll") || isFile(data / "globalgamemanagers") || isFile(data / "data.unity3d")) return data;
    return std::nullopt;
}

std::optional<fs::path> unrealProjectFolder(const fs::path& program) {
    const fs::path folder = program.parent_path();
    // <Project>\Binaries\Win64\<program>
    if (lower(nameOf(folder)) == "win64" && lower(nameOf(folder.parent_path())) == "binaries") {
        const fs::path project = folder.parent_path().parent_path();
        if (lower(nameOf(project)) != "engine" && isFolder(project / "Content")) return project;
    }
    // A small starter at the top of the game's folder, next to <Project>\ and Engine\.
    if (!isFolder(folder / "Engine")) return std::nullopt;
    std::error_code ec;
    for (auto it = fs::directory_iterator(folder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code inner;
        if (!it->is_directory(inner) || lower(nameOf(it->path())) == "engine") continue;
        if (isFolder(it->path() / "Content" / "Paks") && isFolder(it->path() / "Binaries" / "Win64")) return it->path();
    }
    return std::nullopt;
}

EngineFacts readEngineFacts(const fs::path& program, std::stop_token stop) {
    EngineFacts out;
    try {
        if (const auto data = unityDataFolder(program)) readUnity(program, *data, out, stop);
        else if (const auto project = unrealProjectFolder(program)) readUnreal(program, *project, out, stop);
    } catch (const std::exception&) {
        // A file that changes or vanishes while it is read only costs the facts not yet gathered.
    }
    return out;
}

}  // namespace ludoris::inspection::engine
