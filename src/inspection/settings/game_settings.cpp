#include "game_settings.h"

#include "settings_parse.h"
#include "../../platform/sha256.h"
#include "../../platform/text.h"
#include "../../platform/win_handle.h"

#include <knownfolders.h>
#include <powrprof.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>

namespace ludoris::inspection {

extern const char* const kSettingsLocationsJson;

namespace settings {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

struct FileBytes {
    std::string bytes;
    std::int64_t modifiedUtcMicros = 0;
};

// Read-only, sharing everything, so the game keeps full use of its own file.
Result<FileBytes> readBounded(const fs::path& path) {
    const auto failure = [](ErrorCode code, const char* what) {
        return makeError(code, Subsystem::Inspection, what, "error " + std::to_string(GetLastError()));
    };
    UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) {
        const DWORD e = GetLastError();
        if (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION) return failure(ErrorCode::Denied, "Windows refused to open the file.");
        return failure(ErrorCode::NotFound, "The file is not there.");
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info)) return failure(ErrorCode::IoError, "The file could not be read.");
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return failure(ErrorCode::PathUnsafe, "Links and folders are not read.");
    const std::uint64_t size = (std::uint64_t{info.nFileSizeHigh} << 32) | info.nFileSizeLow;
    if (size > kMaxSettingsBytes) return failure(ErrorCode::LimitExceeded, "The file is larger than 1 MiB.");

    FileBytes out;
    out.bytes.resize(static_cast<std::size_t>(size));
    DWORD read = 0;
    if (size > 0 && !ReadFile(file.get(), out.bytes.data(), static_cast<DWORD>(size), &read, nullptr))
        return failure(ErrorCode::IoError, "The file could not be read.");
    out.bytes.resize(read);
    ULARGE_INTEGER time{};
    time.LowPart = info.ftLastWriteTime.dwLowDateTime;
    time.HighPart = info.ftLastWriteTime.dwHighDateTime;
    out.modifiedUtcMicros = static_cast<std::int64_t>(time.QuadPart / 10) - 11'644'473'600'000'000LL;
    return out;
}

GameSettingsFile readFile(const fs::path& path, std::string reader, SettingsLocation location,
                          std::optional<TextFormat> format) {
    GameSettingsFile out;
    out.reader = std::move(reader);
    out.fileName = sanitizeText(pathToUtf8(path.filename()));
    out.location = location;
    auto bytes = readBounded(path);
    if (!bytes) {
        out.status = bytes.error().code == ErrorCode::Denied ? MetricStatus::Denied : MetricStatus::Invalid;
        out.reason = bytes.error().userMessage;
        return out;
    }
    out.modifiedUtcMicros = bytes.value().modifiedUtcMicros;
    if (auto hash = sha256Hex(bytes.value().bytes)) out.sha256 = hash.value();
    const std::string text = decodeText(bytes.value().bytes);
    out.items = recognizedItems(parseSettings(text, format ? *format : formatFor(path, text)));
    return out;
}

bool isFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

// A name that is safe as one path or registry key component.
bool safeComponent(const std::string& s) {
    return !s.empty() && s.size() <= 128 && s != "." && s != ".." &&
           s.find_first_of("\\/:*?\"<>|") == std::string::npos &&
           std::ranges::none_of(s, [](unsigned char c) { return c < 0x20; });
}

std::optional<std::string> shippingProject(const fs::path& exe) {
    const std::string stem = pathToUtf8(exe.stem());
    const std::string l = lower(stem);
    for (const char* suffix : {"-win64-shipping", "-wingdk-shipping"}) {
        if (l.size() > std::strlen(suffix) && l.ends_with(suffix)) {
            const std::string project = stem.substr(0, stem.size() - std::strlen(suffix));
            if (safeComponent(project)) return project;
        }
    }
    return std::nullopt;
}

std::vector<std::string> gameFolderNames(const fs::path& exe);

// Where an Unreal game may keep its settings: under its project's name in local app data (the engine's own place), or,
// with some publishers, under the game's name in Documents\My Games.
std::vector<std::pair<fs::path, SettingsLocation>> unrealConfigFolders(const fs::path& exe, const SettingsRoots& roots) {
    std::vector<std::pair<fs::path, SettingsLocation>> out;
    const std::string project = unrealProjectName(exe);
    if (project.empty()) return out;
    if (!roots.localAppData.empty())
        out.emplace_back(roots.localAppData / pathFromUtf8(project) / "Saved" / "Config", SettingsLocation::LocalAppData);
    if (!roots.documents.empty())
        for (const auto& name : gameFolderNames(exe))
            out.emplace_back(roots.documents / "My Games" / pathFromUtf8(name) / "Saved" / "Config", SettingsLocation::Documents);
    return out;
}

constexpr const char* kUnrealPlatforms[] = {"Windows", "WindowsNoEditor", "WindowsClient", "WinGDK"};

std::optional<GameSettingsFile> readUnreal(const fs::path& exe, const SettingsRoots& roots) {
    std::optional<std::pair<fs::path, SettingsLocation>> newest;
    fs::file_time_type newestTime{};
    for (const auto& [base, location] : unrealConfigFolders(exe, roots))
        for (const char* platform : kUnrealPlatforms) {
            const fs::path candidate = base / platform / "GameUserSettings.ini";
            std::error_code ec;
            if (!isFile(candidate)) continue;
            const auto time = fs::last_write_time(candidate, ec);
            if (!newest || time > newestTime) {
                newest = {candidate, location};
                newestTime = time;
            }
        }
    if (!newest) return std::nullopt;
    return readFile(newest->first, "unreal", newest->second, TextFormat::Ini);
}

// The player's Engine.ini and Scalability.ini beside it, when they set anything Ludoris knows.
std::vector<GameSettingsFile> readUnrealOverrides(const fs::path& exe, const SettingsRoots& roots) {
    std::vector<GameSettingsFile> out;
    const auto folders = unrealConfigFolders(exe, roots);
    for (const auto& [file, id] : {std::pair{"Engine.ini", "unreal_engine"}, std::pair{"Scalability.ini", "unreal_scalability"}}) {
        bool taken = false;
        for (const auto& [base, location] : folders)
            for (const char* platform : kUnrealPlatforms) {
                const fs::path candidate = base / platform / file;
                if (taken || !isFile(candidate)) continue;
                taken = true;
                auto read = readFile(candidate, id, location, TextFormat::Ini);
                if (read.status == MetricStatus::Ok && !read.items.empty()) out.push_back(std::move(read));
            }
    }
    return out;
}

struct RegCloser {
    void operator()(HKEY k) const { RegCloseKey(k); }
};
using UniqueKey = std::unique_ptr<std::remove_pointer_t<HKEY>, RegCloser>;

// "Screenmanager Resolution Width_h182942802" -> "Screenmanager Resolution Width".
std::string withoutHash(const std::string& name) {
    const auto at = name.rfind("_h");
    if (at == std::string::npos || at + 2 >= name.size()) return name;
    for (std::size_t i = at + 2; i < name.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return name;
    }
    return name.substr(0, at);
}

// PlayerPrefs stores ints as REG_DWORD, floats as REG_DWORD holding the 8 bytes of a double, strings as REG_BINARY.
std::optional<std::string> registryText(DWORD type, const BYTE* data, DWORD size) {
    if (type == REG_DWORD && size == sizeof(std::int32_t)) {
        std::int32_t v = 0;
        std::memcpy(&v, data, sizeof v);
        return std::to_string(v);
    }
    if (type == REG_DWORD && size == sizeof(double)) {
        double v = 0;
        std::memcpy(&v, data, sizeof v);
        return std::to_string(v);
    }
    if (type == REG_QWORD && size == sizeof(std::int64_t)) {
        std::int64_t v = 0;
        std::memcpy(&v, data, sizeof v);
        return std::to_string(v);
    }
    if (type == REG_BINARY && size > 0 && data[size - 1] == 0) {
        return std::string(reinterpret_cast<const char*>(data), strnlen(reinterpret_cast<const char*>(data), size));
    }
    return std::nullopt;
}

std::optional<GameSettingsFile> readUnity(const fs::path& exe, const SettingsRoots& roots) {
    const auto names = unityCompanyProduct(exe);
    if (!names) return std::nullopt;
    std::wstring key = roots.userPrefix.empty() ? L"" : roots.userPrefix + L"\\";
    key += L"Software\\" + fromUtf8(names->first) + L"\\" + fromUtf8(names->second);
    HKEY raw = nullptr;
    const LSTATUS opened = RegOpenKeyExW(roots.userRoot, key.c_str(), 0, KEY_QUERY_VALUE, &raw);
    if (opened == ERROR_FILE_NOT_FOUND) return std::nullopt;
    GameSettingsFile out;
    out.reader = "unity";
    out.fileName = "PlayerPrefs";
    out.location = SettingsLocation::Registry;
    if (opened != ERROR_SUCCESS) {
        out.status = opened == ERROR_ACCESS_DENIED ? MetricStatus::Denied : MetricStatus::Invalid;
        out.reason = "Windows did not open the game's settings.";
        return out;
    }
    const UniqueKey handle(raw);

    std::vector<KeyValue> pairs;
    std::vector<wchar_t> name(16'384);
    std::vector<BYTE> data(4096);
    for (DWORD index = 0; index < 5000; ++index) {
        DWORD nameLength = static_cast<DWORD>(name.size());
        DWORD type = 0;
        DWORD dataSize = static_cast<DWORD>(data.size());
        const LSTATUS status = RegEnumValueW(handle.get(), index, name.data(), &nameLength, nullptr, &type, data.data(), &dataSize);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS) continue;   // a value too large to be a setting
        const auto value = registryText(type, data.data(), dataSize);
        if (value) pairs.push_back({"", withoutHash(toUtf8(std::wstring_view(name.data(), nameLength))), *value});
    }
    out.items = recognizedItems(pairs);
    std::ranges::sort(out.items, {}, &SettingItem::key);
    std::string canonical;
    for (const auto& item : out.items) canonical += item.key + "=" + item.value + "\n";
    if (auto hash = sha256Hex(canonical)) out.sha256 = hash.value();
    return out;
}

const fs::path& rootFor(const SettingsRoots& roots, LocationRoot root) {
    switch (root) {
        case LocationRoot::Documents: return roots.documents;
        case LocationRoot::SavedGames: return roots.savedGames;
        case LocationRoot::LocalAppData: break;
    }
    return roots.localAppData;
}

SettingsLocation locationFor(LocationRoot root) {
    switch (root) {
        case LocationRoot::Documents: return SettingsLocation::Documents;
        case LocationRoot::SavedGames: return SettingsLocation::SavedGames;
        case LocationRoot::LocalAppData: break;
    }
    return SettingsLocation::LocalAppData;
}

std::vector<GameSettingsFile> readFromTable(const fs::path& exe, const SettingsRoots& roots) {
    std::vector<GameSettingsFile> out;
    const std::string name = lower(pathToUtf8(exe.filename()));
    for (const auto& entry : embeddedLocationTable()) {
        if (std::ranges::find(entry.exeNames, name) == entry.exeNames.end()) continue;
        for (const auto& file : entry.files) {
            const fs::path& root = rootFor(roots, file.root);
            if (root.empty()) continue;
            const fs::path path = root / pathFromUtf8(file.path);
            if (!isFile(path)) continue;
            const TextFormat format = file.format == "json" ? TextFormat::Json
                                      : file.format == "xml" ? TextFormat::Xml
                                                             : TextFormat::Ini;
            out.push_back(readFile(path, "table", locationFor(file.root), format));
        }
    }
    return out;
}

// ---- finding the file of a game nothing above knows --------------------------------------------------------------------

bool oneOf(std::initializer_list<std::string_view> list, const std::string& value) {
    return std::ranges::find(list, std::string_view(value)) != list.end();
}

// Names a game's settings folder may carry: the folders the program sits in, nearest first, then the program's own name.
std::vector<std::string> gameFolderNames(const fs::path& exe) {
    std::vector<std::string> out;
    // Folders that hold many games or a person's files: nothing at or above them names this game.
    const auto boundary = [](const std::string& l) {
        return oneOf({"common", "steamapps", "steamlibrary", "program files", "program files (x86)", "programs", "epic games",
                      "xboxgames", "gog games", "games", "users", "downloads", "documents", "desktop", "appdata", "local",
                      "locallow", "roaming", "temp"},
                     l);
    };
    const auto add = [&](const std::string& name) {
        const std::string l = lower(name);
        if (name.size() < 3 || !safeComponent(name) || boundary(l)) return;
        if (oneOf({"bin", "bin32", "bin64", "x86", "x64", "x86_64", "win32", "win64", "wingdk", "binaries", "retail", "_retail_",
                   "_classic_", "game", "launcher", "client", "engine", "content", "system", "shipping", "release", "app",
                   "application", "build", "dist"},
                  l))
            return;
        if (std::ranges::none_of(out, [&](const std::string& n) { return lower(n) == l; })) out.push_back(name);
    };
    fs::path dir = exe.parent_path();
    for (int level = 0; level < 4 && dir.has_relative_path(); ++level, dir = dir.parent_path()) {
        const std::string name = pathToUtf8(dir.filename());
        if (boundary(lower(name))) break;
        add(name);
    }
    add(pathToUtf8(exe.stem()));
    return out;
}

// How much a file looks like the player's graphics settings: the number of different things it sets; 0 = not one.
std::size_t settingsScore(const std::vector<SettingItem>& items) {
    std::set<SettingMeaning> meanings;
    for (const auto& item : items) meanings.insert(item.meaning);
    const bool graphics = meanings.contains(SettingMeaning::Width) || meanings.contains(SettingMeaning::VSync) ||
                          meanings.contains(SettingMeaning::FrameCap) || meanings.contains(SettingMeaning::WindowMode);
    return graphics && meanings.size() >= 3 ? meanings.size() : 0;
}

struct Located {
    std::optional<fs::path> path;
    std::size_t score = 0;
    fs::file_time_type written{};
};

constexpr int kMaxEntriesPerFolder = 300;

void searchFolder(const fs::path& folder, Located& best) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec) || fs::is_symlink(folder, ec)) return;
    int visited = 0;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator() && visited < kMaxEntriesPerFolder; it.increment(ec), ++visited) {
        if (it.depth() >= 1) it.disable_recursion_pending();   // the folder itself and one level below it
        std::error_code entry;
        if (!it->is_regular_file(entry) || it->is_symlink(entry)) continue;
        const std::string name = lower(pathToUtf8(it->path().filename()));
        const std::string extension = lower(pathToUtf8(it->path().extension()));
        if (!oneOf({".ini", ".cfg", ".json", ".xml", ".txt"}, extension)) continue;
        if (name.find("default") != std::string::npos || name.find("backup") != std::string::npos) continue;
        if (it->file_size(entry) > kMaxSettingsBytes || entry) continue;
        const auto bytes = readBounded(it->path());
        if (!bytes) continue;
        const std::string text = decodeText(bytes.value().bytes);
        const std::size_t score = settingsScore(recognizedItems(parseSettings(text, formatFor(it->path(), text))));
        if (score == 0) continue;
        const auto written = it->last_write_time(entry);
        if (score > best.score || (score == best.score && written > best.written)) best = {it->path(), score, written};
    }
}

bool isUnder(const fs::path& file, const fs::path& base) {
    if (base.empty()) return false;
    const std::string f = lower(pathToUtf8(file.lexically_normal()));
    std::string b = lower(pathToUtf8(base.lexically_normal()));
    if (!b.ends_with('\\')) b += '\\';
    return f.starts_with(b);
}

SettingsLocation locationOf(const fs::path& file, const SettingsRoots& roots) {
    if (isUnder(file, roots.documents)) return SettingsLocation::Documents;
    if (isUnder(file, roots.savedGames)) return SettingsLocation::SavedGames;
    if (isUnder(file, roots.localAppData)) return SettingsLocation::LocalAppData;
    if (isUnder(file, roots.roamingAppData)) return SettingsLocation::RoamingAppData;
    if (isUnder(file, roots.localAppDataLow)) return SettingsLocation::LocalAppDataLow;
    return SettingsLocation::PlayerChosen;
}

std::optional<std::filesystem::path> knownFolder(const KNOWNFOLDERID& id) {
    PWSTR raw = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw);
    std::optional<std::filesystem::path> out;
    if (SUCCEEDED(hr) && raw) out = std::filesystem::path(raw);
    CoTaskMemFree(raw);
    return out;
}

}  // namespace

SettingsRoots currentUserRoots() {
    SettingsRoots roots;
    roots.documents = knownFolder(FOLDERID_Documents).value_or(std::filesystem::path{});
    roots.savedGames = knownFolder(FOLDERID_SavedGames).value_or(std::filesystem::path{});
    roots.localAppData = knownFolder(FOLDERID_LocalAppData).value_or(std::filesystem::path{});
    roots.roamingAppData = knownFolder(FOLDERID_RoamingAppData).value_or(std::filesystem::path{});
    roots.localAppDataLow = knownFolder(FOLDERID_LocalAppDataLow).value_or(std::filesystem::path{});
    roots.powerPlanId = []() -> std::optional<std::string> {
        GUID* active = nullptr;
        if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active) return std::nullopt;
        char text[40]{};
        sprintf_s(text, "%08lx-%04hx-%04hx-%02x%02x-%02x%02x%02x%02x%02x%02x", active->Data1, active->Data2, active->Data3,
                  active->Data4[0], active->Data4[1], active->Data4[2], active->Data4[3], active->Data4[4],
                  active->Data4[5], active->Data4[6], active->Data4[7]);
        LocalFree(active);
        return std::string(text);
    };
    return roots;
}

Result<std::vector<TableEntry>> parseLocationTable(const nlohmann::json& document) {
    const auto invalid = [](const std::string& why) {
        return makeError(ErrorCode::ValidationFailed, Subsystem::Inspection, "The settings location table is not valid.", why);
    };
    if (!document.is_object() || document.value("schema", "") != "ludoris.settings_locations/1.0")
        return invalid("schema");
    std::vector<TableEntry> out;
    try {
        for (const auto& game : document.at("games")) {
            TableEntry entry;
            entry.id = game.at("id").get<std::string>();
            for (const auto& name : game.at("exe_names")) entry.exeNames.push_back(lower(name.get<std::string>()));
            for (const auto& f : game.at("files")) {
                TableFile file;
                const std::string root = f.at("root").get<std::string>();
                if (root == "documents") file.root = LocationRoot::Documents;
                else if (root == "saved_games") file.root = LocationRoot::SavedGames;
                else if (root == "local_app_data") file.root = LocationRoot::LocalAppData;
                else return invalid("root " + root);
                file.path = f.at("path").get<std::string>();
                const fs::path relative = pathFromUtf8(file.path);
                if (file.path.empty() || relative.is_absolute() || relative.has_root_name() ||
                    std::ranges::any_of(relative, [](const fs::path& part) { return part == ".."; }))
                    return invalid("path " + file.path);
                file.format = f.at("format").get<std::string>();
                if (file.format != "ini" && file.format != "json" && file.format != "xml") return invalid("format " + file.format);
                entry.files.push_back(std::move(file));
            }
            if (entry.id.empty() || entry.exeNames.empty() || entry.files.empty()) return invalid("empty entry");
            out.push_back(std::move(entry));
        }
    } catch (const std::exception& e) {
        return invalid(e.what());
    }
    return out;
}

const std::vector<TableEntry>& embeddedLocationTable() {
    static const std::vector<TableEntry> table = [] {
        auto parsed = parseLocationTable(nlohmann::json::parse(kSettingsLocationsJson, nullptr, false));
        return parsed ? parsed.value() : std::vector<TableEntry>{};
    }();
    return table;
}

std::string unrealProjectName(const std::filesystem::path& executable) {
    const fs::path dir = executable.parent_path();
    if (const auto project = shippingProject(executable)) {
        const std::string platform = lower(pathToUtf8(dir.filename()));
        if ((platform == "win64" || platform == "wingdk") && lower(pathToUtf8(dir.parent_path().filename())) == "binaries")
            return *project;
    }
    // A renamed program: still in <Project>\Binaries\Win64, beside that project's packaged content.
    {
        const std::string platform = lower(pathToUtf8(dir.filename()));
        if ((platform == "win64" || platform == "wingdk") && lower(pathToUtf8(dir.parent_path().filename())) == "binaries") {
            const fs::path project = dir.parent_path().parent_path();
            const std::string name = pathToUtf8(project.filename());
            std::error_code paks;
            if (safeComponent(name) && lower(name) != "engine" && fs::is_directory(project / "Content" / "Paks", paks)) return name;
        }
    }
    // A launcher at the game's root: exactly one <Project>\Binaries\Win64\<Project>-Win64-Shipping.exe below it.
    std::error_code ec;
    std::vector<std::string> found;
    int visited = 0;
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator() && visited < 200; it.increment(ec), ++visited) {
        if (!it->is_directory(ec) || it->is_symlink(ec)) continue;
        const std::string child = pathToUtf8(it->path().filename());
        if (lower(child) == "engine") continue;
        for (const char* platform : {"Win64", "WinGDK"}) {
            const fs::path binaries = it->path() / "Binaries" / platform;
            const std::string suffix = std::string("-") + platform + "-Shipping.exe";
            if (safeComponent(child) && isFile(binaries / pathFromUtf8(child + suffix))) {
                found.push_back(child);
                break;
            }
        }
    }
    return found.size() == 1 ? found.front() : std::string();
}

std::optional<std::pair<std::string, std::string>> unityCompanyProduct(const std::filesystem::path& executable) {
    fs::path data = executable.parent_path() / executable.stem();
    data += "_Data";
    const fs::path info = data / "app.info";
    if (!isFile(info)) return std::nullopt;
    auto bytes = readBounded(info);
    if (!bytes) return std::nullopt;
    const std::string text = decodeText(bytes.value().bytes);
    const auto firstEnd = text.find('\n');
    if (firstEnd == std::string::npos) return std::nullopt;
    const auto trimmed = [](std::string s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
        return s;
    };
    const std::string company = trimmed(text.substr(0, firstEnd));
    const std::string product = trimmed(text.substr(firstEnd + 1, text.find('\n', firstEnd + 1) - firstEnd - 1));
    if (!safeComponent(company) || !safeComponent(product)) return std::nullopt;
    return std::make_pair(company, product);
}

std::optional<std::filesystem::path> locateSettingsFile(const std::filesystem::path& executable, const SettingsRoots& roots) {
    Located best;
    const fs::path myGames = roots.documents.empty() ? fs::path{} : roots.documents / "My Games";
    for (const auto& name : gameFolderNames(executable)) {
        for (const fs::path* root : std::initializer_list<const fs::path*>{&myGames, &roots.documents, &roots.savedGames,
                                                                           &roots.localAppData, &roots.roamingAppData,
                                                                           &roots.localAppDataLow}) {
            if (!root->empty()) searchFolder(*root / pathFromUtf8(name), best);
        }
    }
    return best.path;
}

std::vector<GameSettingsFile> readGameSettings(const GameSettingsRequest& request, const SettingsRoots& roots) {
    std::vector<GameSettingsFile> out;
    if (auto unreal = readUnreal(request.executable, roots)) out.push_back(std::move(*unreal));
    for (auto& file : readUnrealOverrides(request.executable, roots)) out.push_back(std::move(file));
    if (auto unity = readUnity(request.executable, roots)) out.push_back(std::move(*unity));
    for (auto& file : readFromTable(request.executable, roots)) out.push_back(std::move(file));
    if (request.foundFile)
        out.push_back(readFile(*request.foundFile, "found", locationOf(*request.foundFile, roots), std::nullopt));
    if (request.chosenFile) out.push_back(readFile(*request.chosenFile, "player", SettingsLocation::PlayerChosen, std::nullopt));
    return out;
}

}  // namespace settings
}  // namespace ludoris::inspection
