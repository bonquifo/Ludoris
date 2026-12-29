#include "observer_sources.h"

#include "../../platform/text.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace ludoris::capture {

void to_json(nlohmann::json& j, const CacheMeasure& m) {
    j = nlohmann::json{{"id", m.id},
                       {"files", m.files},
                       {"bytes", m.bytes},
                       {"newest_utc_us", m.newestUtcMicros},
                       {"truncated", m.truncated}};
}

namespace {

constexpr int kMaxDepth = 2;
constexpr std::int64_t kMaxEntries = 20000;
constexpr auto kMaxTime = std::chrono::seconds(2);
constexpr std::int64_t kMaxManifestBytes = 64 * 1024;
constexpr int kMaxManifests = 2000;

struct Walk {
    CacheMeasure measure;
    std::int64_t entries = 0;
    std::chrono::steady_clock::time_point deadline;

    void folder(const std::filesystem::path& dir, int depth) {
        WIN32_FIND_DATAW data{};
        const HANDLE find = FindFirstFileExW((dir / L"*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) return;
        do {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..") continue;
            if (++entries > kMaxEntries || std::chrono::steady_clock::now() > deadline) {
                measure.truncated = true;
                break;
            }
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;   // never follow links out of the cache
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (depth < kMaxDepth) folder(dir / name, depth + 1);
                else measure.truncated = true;
                continue;
            }
            ++measure.files;
            measure.bytes += (static_cast<std::int64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            ULARGE_INTEGER t{};
            t.LowPart = data.ftLastWriteTime.dwLowDateTime;
            t.HighPart = data.ftLastWriteTime.dwHighDateTime;
            constexpr std::uint64_t kEpochDelta = 116444736000000000ULL;
            if (t.QuadPart > kEpochDelta)
                measure.newestUtcMicros = std::max(measure.newestUtcMicros, static_cast<std::int64_t>((t.QuadPart - kEpochDelta) / 10));
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
};

std::filesystem::path localAppData() {
    PWSTR path = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &path)) && path) out = path;
    if (path) CoTaskMemFree(path);
    return out;
}

std::wstring lowerWide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

// The quoted value of `"key"  "value"` in a Steam key-values file.
std::optional<std::string> acfValue(const std::string& text, const std::string& key) {
    const auto at = text.find('"' + key + '"');
    if (at == std::string::npos) return std::nullopt;
    const auto open = text.find('"', at + key.size() + 2);
    if (open == std::string::npos) return std::nullopt;
    const auto close = text.find('"', open + 1);
    if (close == std::string::npos) return std::nullopt;
    return text.substr(open + 1, close - open - 1);
}

class SystemShaderCacheSource final : public IShaderCacheSource {
public:
    std::vector<CacheMeasure> measure(const std::filesystem::path& gameExecutable) override {
        std::vector<CacheMeasure> out;
        const auto local = localAppData();
        const auto add = [&](const char* id, const std::filesystem::path& folder) {
            std::error_code ec;
            if (!folder.empty() && std::filesystem::is_directory(folder, ec)) out.push_back(measureCacheFolder(id, folder));
        };
        if (!local.empty()) {
            add("nvidia_dx", local / L"NVIDIA" / L"DXCache");
            add("nvidia_gl", local / L"NVIDIA" / L"GLCache");
            add("d3d", local / L"D3DSCache");
        }
        if (const auto appId = steamAppId(gameExecutable)) {
            // ...\steamapps\common\<game>\... -> ...\steamapps\shadercache\<appid>
            std::filesystem::path steamapps;
            for (const auto& part : gameExecutable) {
                steamapps /= part;
                if (lowerWide(part.wstring()) == L"steamapps") break;
            }
            add("steam", steamapps / L"shadercache" / *appId);
        }
        return out;
    }
};

}  // namespace

CacheMeasure measureCacheFolder(const std::string& id, const std::filesystem::path& folder) {
    Walk walk;
    walk.measure.id = id;
    walk.deadline = std::chrono::steady_clock::now() + kMaxTime;
    walk.folder(folder, 0);
    return walk.measure;
}

std::optional<std::string> steamAppId(const std::filesystem::path& executable) {
    std::filesystem::path steamapps;
    std::wstring installDir;
    bool seenSteamapps = false, seenCommon = false;
    for (const auto& part : executable) {
        const std::wstring lower = lowerWide(part.wstring());
        if (!seenSteamapps) {
            steamapps /= part;
            seenSteamapps = lower == L"steamapps";
        } else if (!seenCommon) {
            if (lower != L"common") return std::nullopt;
            seenCommon = true;
        } else {
            installDir = lower;
            break;
        }
    }
    if (installDir.empty()) return std::nullopt;
    std::error_code ec;
    int looked = 0;
    for (const auto& entry : std::filesystem::directory_iterator(steamapps, ec)) {
        const std::wstring name = entry.path().filename().wstring();
        if (!name.starts_with(L"appmanifest_") || !name.ends_with(L".acf")) continue;
        if (++looked > kMaxManifests) break;
        if (static_cast<std::int64_t>(entry.file_size(ec)) > kMaxManifestBytes) continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        const std::string body = text.str();
        const auto dir = acfValue(body, "installdir");
        const auto id = acfValue(body, "appid");
        if (!dir || !id || lowerWide(fromUtf8(*dir)) != installDir) continue;
        if (id->empty() || id->size() > 12 || !std::all_of(id->begin(), id->end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        return id;
    }
    return std::nullopt;
}

std::shared_ptr<IShaderCacheSource> makeSystemShaderCacheSource() { return std::make_shared<SystemShaderCacheSource>(); }

}  // namespace ludoris::capture
