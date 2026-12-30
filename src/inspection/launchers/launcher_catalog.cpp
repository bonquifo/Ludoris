#include "launcher_catalog.h"

#include "../../platform/text.h"
#include "../steam_library.h"
#include "../version_info.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <map>

namespace ludoris::inspection {

extern const char* const kEmbeddedLauncherRulesJson;

namespace {

namespace fs = std::filesystem;

constexpr int kMaxEpicManifests = 2000;
constexpr std::uintmax_t kMaxSmallFile = 1024 * 1024;
constexpr int kAncestors = 4;                // how far above the program a game's own info file is looked for
constexpr int kMaxCoverFiles = 200;

struct Rule {
    std::string launcher;
    std::vector<std::wstring> keyPrefix, uninstallContains, publisherContains;
};
struct Rules {
    std::map<std::string, std::string> labels;
    std::vector<std::string> ids;
    std::vector<Rule> uninstall;
    std::vector<std::wstring> genericProducts, genericFolders;
};

std::wstring lowered(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

std::vector<std::wstring> words(const nlohmann::json& j, const char* key) {
    std::vector<std::wstring> out;
    if (const auto it = j.find(key); it != j.end())
        for (const auto& v : *it) out.push_back(lowered(fromUtf8(v.get<std::string>())));
    return out;
}

const Rules& rules() {
    static const Rules loaded = [] {
        Rules r;
        const auto j = nlohmann::json::parse(kEmbeddedLauncherRulesJson);
        for (const auto& l : j.at("launchers")) {
            r.ids.push_back(l.at("id").get<std::string>());
            r.labels[r.ids.back()] = l.at("label").get<std::string>();
        }
        for (const auto& u : j.at("uninstallRules"))
            r.uninstall.push_back({u.at("launcher").get<std::string>(), words(u, "keyPrefix"), words(u, "uninstallContains"),
                                   words(u, "publisherContains")});
        r.genericProducts = words(j, "genericProductNames");
        r.genericFolders = words(j, "genericFolderNames");
        return r;
    }();
    return loaded;
}

// A launcher's title without the marks stores put on it, trimmed; empty when nothing readable is left.
std::string cleanTitle(const std::string& title) {
    std::wstring w = fromUtf8(title);
    std::wstring out;
    for (const wchar_t c : w) {
        if (c == 0x00AE || c == 0x2122 || c == 0x00A9 || c < 0x20) continue;
        out.push_back(c);
    }
    while (!out.empty() && std::iswspace(out.back())) out.pop_back();
    std::size_t first = 0;
    while (first < out.size() && std::iswspace(out[first])) ++first;
    out = out.substr(first);
    if (out.size() > 200) out.resize(200);
    return toUtf8(out);
}

std::wstring comparable(const fs::path& p) {
    std::wstring s = lowered(p.lexically_normal().wstring());
    std::replace(s.begin(), s.end(), L'/', L'\\');
    while (!s.empty() && s.back() == L'\\') s.pop_back();
    return s;
}

// Whether `folder` holds `file`. A drive root or an empty path holds nothing for this purpose.
bool holds(const fs::path& folder, const fs::path& file) {
    if (folder.empty()) return false;
    const fs::path normal = folder.lexically_normal();
    if (normal.relative_path().empty()) return false;
    const std::wstring base = comparable(normal);
    const std::wstring name = lowered(normal.filename().wstring());
    if (name == L"program files" || name == L"program files (x86)") return false;
    const std::wstring whole = comparable(file);
    return whole.size() > base.size() && whole.compare(0, base.size(), base) == 0 && whole[base.size()] == L'\\';
}

std::optional<std::string> readSmall(const fs::path& file) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec || size > kMaxSmallFile) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::string data(static_cast<std::size_t>(size), '\0');
    in.read(data.data(), static_cast<std::streamsize>(size));
    if (in.gcount() != static_cast<std::streamsize>(size)) return std::nullopt;
    if (data.size() >= 3 && data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);
    return data;
}

std::optional<nlohmann::json> readJson(const fs::path& file) {
    const auto text = readSmall(file);
    if (!text) return std::nullopt;
    auto j = nlohmann::json::parse(*text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return std::nullopt;
    return j;
}

std::string stringOf(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool genericProduct(const std::wstring& name) {
    const std::wstring n = lowered(name);
    return std::find(rules().genericProducts.begin(), rules().genericProducts.end(), n) != rules().genericProducts.end();
}
bool genericFolder(const std::wstring& name) {
    const std::wstring n = lowered(name);
    return std::find(rules().genericFolders.begin(), rules().genericFolders.end(), n) != rules().genericFolders.end();
}

// ProductName, then the install folder, then the program's name.
void fallbackTitle(const fs::path& exe, const fs::path& installFolder, LauncherMatch& out) {
    if (const auto info = readVersionInfo(exe); info && info.value().productName) {
        const std::string product = cleanTitle(*info.value().productName);
        if (!product.empty() && !genericProduct(fromUtf8(product))) {
            out.title = product;
            out.titleSource = TitleSource::Version;
            return;
        }
    }
    fs::path folder = installFolder;
    if (folder.empty()) {
        for (fs::path p = exe.parent_path(); !p.relative_path().empty(); p = p.parent_path()) {
            const std::wstring name = lowered(p.filename().wstring());
            if (name == L"program files" || name == L"program files (x86)" || name == L"common") break;
            if (genericFolder(name)) continue;
            folder = p;
            break;
        }
    }
    const std::string named = cleanTitle(pathToUtf8(folder.filename()));
    if (!named.empty() && !genericFolder(fromUtf8(named))) {
        out.title = named;
        out.titleSource = TitleSource::Folder;
        return;
    }
    out.title = cleanTitle(pathToUtf8(exe.stem()));
    out.titleSource = TitleSource::Folder;
}

bool steam(const fs::path& exe, LauncherMatch& out, fs::path& installFolder) {
    const auto game = steamGameFor(exe);
    if (!game) return false;
    out.launcher = "steam";
    out.appId = game->appId;
    out.evidence = "Steam manifest appmanifest_" + game->appId + ".acf";
    installFolder = game->installFolder;
    const std::string name = cleanTitle(game->name);
    if (!name.empty()) {
        out.title = name;
        out.titleSource = TitleSource::Launcher;
    }
    return true;
}

bool epic(const fs::path& exe, const LauncherSources& s, LauncherMatch& out, fs::path& installFolder) {
    if (s.programData.empty()) return false;
    std::error_code ec;
    int seen = 0;
    for (fs::directory_iterator it(s.programData / L"Epic" / L"EpicGamesLauncher" / L"Data" / L"Manifests", ec), end;
         !ec && it != end && seen < kMaxEpicManifests; it.increment(ec)) {
        if (lowered(it->path().extension().wstring()) != L".item") continue;
        ++seen;
        const auto j = readJson(it->path());
        if (!j) continue;
        const fs::path location = pathFromUtf8(stringOf(*j, "InstallLocation"));
        if (!holds(location, exe)) continue;
        out.launcher = "epic";
        out.appId = stringOf(*j, "CatalogItemId").substr(0, 64);
        out.evidence = "Epic Games manifest";
        installFolder = location;
        const std::string name = cleanTitle(stringOf(*j, "DisplayName"));
        if (!name.empty()) {
            out.title = name;
            out.titleSource = TitleSource::Launcher;
        }
        return true;
    }
    return false;
}

bool gog(const fs::path& exe, LauncherMatch& out, fs::path& installFolder) {
    fs::path folder = exe.parent_path();
    for (int up = 0; up < kAncestors && !folder.relative_path().empty(); ++up, folder = folder.parent_path()) {
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = lowered(it->path().filename().wstring());
            if (name.rfind(L"goggame-", 0) != 0 || lowered(it->path().extension().wstring()) != L".info") continue;
            const auto j = readJson(it->path());
            if (!j) continue;
            out.launcher = "gog";
            out.appId = stringOf(*j, "gameId").substr(0, 64);
            out.evidence = "GOG info file";
            installFolder = folder;
            const std::string title = cleanTitle(stringOf(*j, "name"));
            if (!title.empty()) {
                out.title = title;
                out.titleSource = TitleSource::Launcher;
            }
            return true;
        }
    }
    return false;
}

std::optional<std::string> xmlAttribute(const std::string& xml, const std::string& name) {
    const std::string wanted = name + "=\"";
    const auto at = xml.find(wanted);
    if (at == std::string::npos) return std::nullopt;
    const auto from = at + wanted.size();
    const auto to = xml.find('"', from);
    if (to == std::string::npos) return std::nullopt;
    std::string value = xml.substr(from, to - from);
    const std::pair<const char*, const char*> escapes[] = {{"&amp;", "&"}, {"&apos;", "'"}, {"&quot;", "\""},
                                                           {"&lt;", "<"}, {"&gt;", ">"}};
    for (const auto& [escaped, plain] : escapes)
        for (auto p = value.find(escaped); p != std::string::npos; p = value.find(escaped, p + 1))
            value.replace(p, std::char_traits<char>::length(escaped), plain);
    return value;
}

bool xbox(const fs::path& exe, LauncherMatch& out, fs::path& installFolder) {
    fs::path folder = exe.parent_path();
    for (int up = 0; up < kAncestors && !folder.relative_path().empty(); ++up, folder = folder.parent_path()) {
        std::error_code ec;
        const fs::path config = folder / L"MicrosoftGame.config";
        if (!fs::is_regular_file(config, ec)) continue;
        const auto xml = readSmall(config);
        if (!xml) return false;
        out.launcher = "xbox";
        out.evidence = "MicrosoftGame.config";
        installFolder = folder;
        const auto name = xmlAttribute(*xml, "DefaultDisplayName");
        if (name && name->rfind("ms-resource:", 0) != 0) {
            const std::string title = cleanTitle(*name);
            if (!title.empty()) {
                out.title = title;
                out.titleSource = TitleSource::Launcher;
            }
        }
        return true;
    }
    return false;
}

std::wstring unquoted(std::wstring s) {
    if (s.size() > 1 && s.front() == L'"') {
        const auto close = s.find(L'"', 1);
        if (close != std::wstring::npos) return s.substr(1, close - 1);
    }
    return s;
}

bool containsAny(const std::wstring& text, const std::vector<std::wstring>& parts) {
    const std::wstring t = lowered(text);
    return std::any_of(parts.begin(), parts.end(), [&](const std::wstring& p) { return t.find(p) != std::wstring::npos; });
}

std::string launcherOfEntry(const UninstallEntry& e) {
    const std::wstring key = lowered(e.key);
    for (const auto& rule : rules().uninstall) {
        const bool keyMatches = std::any_of(rule.keyPrefix.begin(), rule.keyPrefix.end(),
                                            [&](const std::wstring& p) { return key.rfind(p, 0) == 0; });
        if (keyMatches || containsAny(e.uninstallString, rule.uninstallContains) || containsAny(e.publisher, rule.publisherContains))
            return rule.launcher;
    }
    return "none";
}

bool installedPrograms(const fs::path& exe, const LauncherSources& s, LauncherMatch& out, fs::path& installFolder) {
    if (!s.registry) return false;
    const auto entries = s.registry->uninstallEntries();
    const UninstallEntry* best = nullptr;
    std::size_t length = 0;
    for (const auto& e : entries) {
        const fs::path location = unquoted(e.installLocation);
        if (!holds(location, exe)) continue;
        const auto size = comparable(location).size();
        if (size > length) {
            best = &e;
            length = size;
        }
    }
    if (!best) return false;
    out.launcher = launcherOfEntry(*best);
    out.evidence = "Windows installed programs list";
    installFolder = unquoted(best->installLocation);
    const std::string title = cleanTitle(toUtf8(best->displayName));
    if (!title.empty()) {
        out.title = title;
        out.titleSource = TitleSource::Uninstall;
    }
    return true;
}

bool itch(const fs::path& exe, LauncherMatch& out, fs::path& installFolder) {
    std::vector<fs::path> parts(exe.begin(), exe.end());
    fs::path prefix;
    for (std::size_t i = 0; i + 3 < parts.size(); ++i) {
        prefix /= parts[i];
        if (lowered(parts[i].wstring()) != L"itch" || lowered(parts[i + 1].wstring()) != L"apps") continue;
        out.launcher = "itch";
        out.evidence = "itch install folder";
        installFolder = prefix / parts[i + 1] / parts[i + 2];
        return true;
    }
    return false;
}

std::uint32_t big(const unsigned char* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

}  // namespace

LauncherMatch identifyGame(const fs::path& executable, const LauncherSources& sources) {
    LauncherMatch out;
    fs::path installFolder;
    const bool found = steam(executable, out, installFolder) || epic(executable, sources, out, installFolder) ||
                       gog(executable, out, installFolder) || xbox(executable, out, installFolder) ||
                       installedPrograms(executable, sources, out, installFolder) || itch(executable, out, installFolder);
    if (!found) installFolder.clear();
    if (out.title.empty()) fallbackTitle(executable, installFolder, out);
    return out;
}

std::string launcherLabel(const std::string& id) {
    const auto it = rules().labels.find(id);
    return it == rules().labels.end() ? "Launcher not identified" : it->second;
}

const std::vector<std::string>& launcherIds() { return rules().ids; }

std::vector<fs::path> steamRoots(const fs::path& executable, const LauncherSources& sources) {
    std::vector<fs::path> roots;
    if (sources.registry)
        for (const auto& e : sources.registry->uninstallEntries()) {
            if (lowered(e.key) != L"steam" || e.uninstallString.empty()) continue;
            const fs::path folder = fs::path(unquoted(e.uninstallString)).parent_path();
            if (!folder.empty()) roots.push_back(folder);
        }
    if (const auto game = steamGameFor(executable)) roots.push_back(game->library);
    return roots;
}

std::optional<CoverArt> steamCoverArt(const std::vector<fs::path>& roots, const std::string& appId) {
    if (appId.empty() || appId.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
    const std::wstring id = fromUtf8(appId);
    const auto stamped = [](const fs::path& file) -> std::optional<CoverArt> {
        std::error_code ec;
        const auto size = fs::file_size(file, ec);
        if (ec) return std::nullopt;
        const auto time = fs::last_write_time(file, ec);
        if (ec) return std::nullopt;
        return CoverArt{file, std::to_string(size) + ":" + std::to_string(time.time_since_epoch().count())};
    };
    for (const auto& root : roots) {
        const fs::path cache = root / L"appcache" / L"librarycache";
        std::error_code ec;
        const fs::path flat = cache / (id + L"_library_600x900.jpg");
        if (fs::is_regular_file(flat, ec)) return stamped(flat);

        std::vector<fs::path> pictures;
        int seen = 0;
        for (fs::recursive_directory_iterator it(cache / id, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end && seen < kMaxCoverFiles; it.increment(ec)) {
            if (it.depth() > 1) {
                it.disable_recursion_pending();
                continue;
            }
            ++seen;
            const std::wstring ext = lowered(it->path().extension().wstring());
            if (ext == L".jpg" || ext == L".jpeg" || ext == L".png") pictures.push_back(it->path());
        }
        std::sort(pictures.begin(), pictures.end());
        for (const auto& p : pictures) {
            const std::wstring name = lowered(p.filename().wstring());
            if (name.rfind(L"library_600x900", 0) == 0 || name.rfind(L"library_capsule", 0) == 0) return stamped(p);
        }
        // Otherwise the largest picture at least 300 px wide, portraits first.
        const fs::path* best = nullptr;
        std::pair<bool, long long> bestScore{false, 0};
        for (const auto& p : pictures) {
            const auto size = imageSize(p);
            if (!size || size->first < 300) continue;
            const std::pair<bool, long long> score{size->second > size->first,
                                                   static_cast<long long>(size->first) * size->second};
            if (!best || score > bestScore) {
                best = &p;
                bestScore = score;
            }
        }
        if (best) return stamped(*best);
    }
    return std::nullopt;
}

std::optional<std::pair<int, int>> imageSize(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    unsigned char head[24] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    if (in.gcount() < 4) return std::nullopt;
    const bool png = in.gcount() >= 24 && head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G';
    if (png) return std::pair<int, int>{static_cast<int>(big(head + 16)), static_cast<int>(big(head + 20))};
    if (head[0] != 0xFF || head[1] != 0xD8) return std::nullopt;
    in.clear();
    in.seekg(2);
    for (int segment = 0; segment < 64 && in; ++segment) {
        int marker = in.get();
        if (marker != 0xFF) return std::nullopt;
        do marker = in.get();
        while (marker == 0xFF);
        unsigned char length[2];
        if (!in.read(reinterpret_cast<char*>(length), 2)) return std::nullopt;
        const int bytes = (length[0] << 8) | length[1];
        if (bytes < 2) return std::nullopt;
        const bool frame = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (frame) {
            unsigned char body[5];
            if (!in.read(reinterpret_cast<char*>(body), 5)) return std::nullopt;
            return std::pair<int, int>{(body[3] << 8) | body[4], (body[1] << 8) | body[2]};
        }
        in.seekg(bytes - 2, std::ios::cur);
    }
    return std::nullopt;
}

}  // namespace ludoris::inspection
