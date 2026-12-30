#include "steam_library.h"

#include "../platform/text.h"

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace ludoris::inspection {

namespace {

constexpr int kMaxManifests = 2000;
constexpr std::uintmax_t kMaxManifestBytes = 256 * 1024;

std::wstring lowered(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

// The value of `"key"  "value"` on a line of a Steam manifest, or nullopt.
std::optional<std::string> valueOf(const std::string& line, const std::string& key) {
    const std::string quoted = "\"" + key + "\"";
    const auto at = line.find(quoted);
    if (at == std::string::npos) return std::nullopt;
    const auto open = line.find('"', at + quoted.size());
    if (open == std::string::npos) return std::nullopt;
    const auto close = line.find('"', open + 1);
    if (close == std::string::npos) return std::nullopt;
    return line.substr(open + 1, close - open - 1);
}

}  // namespace

std::optional<SteamGame> steamGameFor(const std::filesystem::path& executable) {
    // ...\steamapps\common\<install folder>\...
    std::filesystem::path steamapps;
    std::wstring installFolder;
    std::filesystem::path prefix;
    std::vector<std::filesystem::path> parts(executable.begin(), executable.end());
    for (std::size_t i = 0; i + 2 < parts.size(); ++i) {
        prefix /= parts[i];
        if (lowered(parts[i].wstring()) == L"steamapps" && lowered(parts[i + 1].wstring()) == L"common") {
            steamapps = prefix;
            installFolder = parts[i + 2].wstring();
            break;
        }
    }
    if (steamapps.empty() || installFolder.empty()) return std::nullopt;
    const std::wstring wanted = lowered(installFolder);

    std::error_code ec;
    int seen = 0;
    for (std::filesystem::directory_iterator it(steamapps, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = lowered(it->path().filename().wstring());
        if (name.rfind(L"appmanifest_", 0) != 0 || it->path().extension() != L".acf") continue;
        if (++seen > kMaxManifests) break;
        std::error_code sizeError;
        if (std::filesystem::file_size(it->path(), sizeError) > kMaxManifestBytes || sizeError) continue;
        std::ifstream file(it->path(), std::ios::binary);
        std::string line, appId, installDir, title;
        while (std::getline(file, line)) {
            if (auto v = valueOf(line, "appid")) appId = *v;
            if (auto v = valueOf(line, "installdir")) installDir = *v;
            if (title.empty()) { if (auto v = valueOf(line, "name")) title = *v; }
        }
        if (appId.empty() || appId.find_first_not_of("0123456789") != std::string::npos) continue;
        if (lowered(pathFromUtf8(installDir).wstring()) != wanted) continue;   // the manifest is UTF-8
        return SteamGame{appId, steamapps / L"shadercache" / std::filesystem::path(appId), title,
                         steamapps / L"common" / pathFromUtf8(installDir), steamapps.parent_path()};
    }
    return std::nullopt;
}

}  // namespace ludoris::inspection
