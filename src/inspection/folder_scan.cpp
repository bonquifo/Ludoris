#include "folder_scan.h"

#include "../platform/text.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <set>

namespace ludoris::inspection {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

const std::set<std::string>& archiveExtensions() {
    static const std::set<std::string> s = {".pak", ".utoc", ".ucas", ".ubulk", ".bundle", ".assets", ".ress", ".rpf", ".archive", ".vpk",
                                            ".wad", ".bnk", ".pck", ".bsa", ".ba2", ".big", ".cpk", ".forge", ".xp3", ".npk", ".sarc",
                                            ".bank", ".fsb", ".dat0", ".arc"};
    return s;
}

const std::set<std::string>& knownRuntimeNames() {
    static const std::set<std::string> s = {"vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "concrt140.dll",
                                            "ucrtbase.dll", "msvcr120.dll", "msvcp120.dll", "msvcr110.dll", "msvcp110.dll", "msvcr100.dll",
                                            "steam_api64.dll", "steam_api.dll", "d3dcompiler_47.dll", "d3dcompiler_43.dll", "xinput1_3.dll",
                                            "xinput1_4.dll", "xinput9_1_0.dll", "openal32.dll", "physx3_x64.dll", "physxcore_64.dll",
                                            "dstorage.dll", "dstoragecore.dll", "nvngx_dlss.dll", "nvngx_dlssg.dll", "libxess.dll",
                                            "unityplayer.dll", "gameassembly.dll", "mono-2.0-bdwgc.dll", "bink2w64.dll", "eossdk-win64-shipping.dll"};
    return s;
}

struct Frame {
    std::filesystem::path dir;
    std::string rel;     // backslash separated, empty for the root
    int depth;
};

}  // namespace

void to_json(nlohmann::json& j, const FolderScan& s) {
    nlohmann::json byExt = nlohmann::json::object();
    for (const auto& [ext, c] : s.archivesByExtension) byExt[ext] = {{"count", c.count}, {"bytes", c.bytes}};
    j = nlohmann::json{{"filesVisited", s.filesVisited},
                       {"directoriesVisited", s.directoriesVisited},
                       {"reparsePointsSkipped", s.reparsePointsSkipped},
                       {"depthLimit", s.depthLimit},
                       {"truncated", s.truncated},
                       {"timedOut", s.timedOut},
                       {"canceled", s.canceled},
                       {"archives", {{"count", s.archives.count}, {"bytes", s.archives.bytes}, {"byExtension", byExt}}},
                       {"dlls", {{"count", s.dlls.count}}},
                       {"executables", {{"count", s.executables.count}}},
                       {"knownRuntimeLibraries", s.knownRuntimeLibraries}};
}

Result<FolderScan> scanInstallFolder(const std::filesystem::path& root, const FolderScanLimits& limits, std::stop_token stop) {
    DWORD rootAttrs = GetFileAttributesW(root.c_str());
    if (rootAttrs == INVALID_FILE_ATTRIBUTES || !(rootAttrs & FILE_ATTRIBUTE_DIRECTORY))
        return makeError(ErrorCode::NotFound, Subsystem::Inspection, "The install folder was not found.", pathToUtf8(root));

    FolderScan scan;
    scan.depthLimit = limits.maxDepth;
    const auto deadline = std::chrono::steady_clock::now() + limits.budget;
    std::set<std::string> runtimeSeen;
    std::vector<Frame> stack{{root, "", 0}};

    while (!stack.empty()) {
        if (stop.stop_requested()) { scan.canceled = true; break; }
        if (std::chrono::steady_clock::now() > deadline) { scan.timedOut = true; break; }
        Frame f = std::move(stack.back());
        stack.pop_back();

        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileExW((f.dir / L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;   // unreadable folder: skipped, not fatal
        std::vector<Frame> subdirs;
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            if (stop.stop_requested()) { scan.canceled = true; break; }
            if (scan.filesVisited + scan.directoriesVisited >= limits.maxEntries) { scan.truncated = true; break; }
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                ++scan.reparsePointsSkipped;
                continue;
            }
            const std::string nameUtf8 = toUtf8(name);
            const std::string rel = f.rel.empty() ? nameUtf8 : f.rel + "\\" + nameUtf8;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                ++scan.directoriesVisited;
                scan.entries.push_back({rel, true});
                if (f.depth + 1 <= limits.maxDepth) subdirs.push_back({f.dir / name, rel, f.depth + 1});
                continue;
            }
            ++scan.filesVisited;
            scan.entries.push_back({rel, false});
            const std::int64_t size = (static_cast<std::int64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            const std::string lname = lower(nameUtf8);
            const auto dot = lname.find_last_of('.');
            const std::string ext = dot == std::string::npos ? "" : lname.substr(dot);
            if (archiveExtensions().count(ext)) {
                ++scan.archives.count;
                scan.archives.bytes += size;
                auto& c = scan.archivesByExtension[ext];
                ++c.count;
                c.bytes += size;
            } else if (ext == ".dll") {
                ++scan.dlls.count;
                if (knownRuntimeNames().count(lname) && runtimeSeen.insert(lname).second) scan.knownRuntimeLibraries.push_back(lname);
            } else if (ext == ".exe") {
                ++scan.executables.count;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (scan.canceled || scan.truncated) break;
        for (auto it = subdirs.rbegin(); it != subdirs.rend(); ++it) stack.push_back(std::move(*it));
    }

    std::sort(scan.entries.begin(), scan.entries.end(), [](const ScanEntry& a, const ScanEntry& b) {
        const std::string la = lower(a.relPath), lb = lower(b.relPath);
        return la != lb ? la < lb : a.relPath < b.relPath;
    });
    std::sort(scan.knownRuntimeLibraries.begin(), scan.knownRuntimeLibraries.end());
    return scan;
}

}  // namespace ludoris::inspection
