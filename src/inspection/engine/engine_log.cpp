#include "engine_log.h"

#include "../../platform/text.h"

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <regex>
#include <string_view>
#include <vector>

namespace ludoris::inspection {

extern const char* const kEmbeddedEngineLogRulesJson;

}  // namespace ludoris::inspection

namespace ludoris::inspection::engine {

namespace {

constexpr std::int64_t kTailBytes = 4 * 1024 * 1024;
constexpr std::size_t kLineLimit = 512;   // recognized lines are short; a longer one is cut, not skipped

struct Rule {
    std::string kind, contains, id, group;
    std::vector<std::string> ids;
    std::regex pattern;
};

const std::vector<Rule>& rulesFor(const std::string& engine) {
    static const auto load = [](const char* which) {
        std::vector<Rule> out;
        const auto json = nlohmann::json::parse(kEmbeddedEngineLogRulesJson, nullptr, false);
        if (!json.is_object() || !json.contains(which)) return out;
        for (const auto& r : json[which]) {
            Rule rule;
            rule.kind = r.value("kind", "");
            rule.contains = r.value("contains", "");
            rule.id = r.value("id", "");
            rule.group = r.value("group", "");
            if (r.contains("ids")) rule.ids = r["ids"].get<std::vector<std::string>>();
            rule.pattern = std::regex(r.value("pattern", ""), std::regex::ECMAScript | std::regex::optimize);
            out.push_back(std::move(rule));
        }
        return out;
    };
    static const std::vector<Rule> unity = load("unity"), unreal = load("unreal"), none;
    return engine == "unity" ? unity : engine == "unreal" ? unreal : none;
}

// A company, product or project name used as one folder name: nothing that could step elsewhere.
bool plainName(const std::string& name) {
    return !name.empty() && name.size() <= 128 && name != "." && name != ".." &&
           name.find_first_of("\\/:*?\"<>|") == std::string::npos &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= 0x20; });
}

std::optional<std::filesystem::path> knownFolder(const KNOWNFOLDERID& id) {
    PWSTR raw = nullptr;
    std::optional<std::filesystem::path> out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw)) && raw) out = std::filesystem::path(raw);
    CoTaskMemFree(raw);
    return out;
}

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    ~Handle() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};

}  // namespace

LogFolders userLogFolders() {
    return {knownFolder(FOLDERID_LocalAppData).value_or(std::filesystem::path{}),
            knownFolder(FOLDERID_LocalAppDataLow).value_or(std::filesystem::path{})};
}

std::optional<std::filesystem::path> engineLogPath(const EngineFacts& facts, const LogFolders& folders) {
    if (facts.engine == "unity") {
        if (folders.localAppDataLow.empty() || !plainName(facts.company) || !plainName(facts.product)) return std::nullopt;
        return folders.localAppDataLow / pathFromUtf8(facts.company) / pathFromUtf8(facts.product) / "Player.log";
    }
    if (facts.engine == "unreal") {
        if (folders.localAppData.empty() || !plainName(facts.project)) return std::nullopt;
        return folders.localAppData / pathFromUtf8(facts.project) / "Saved" / "Logs" / pathFromUtf8(facts.project + ".log");
    }
    return std::nullopt;
}

nlohmann::json recognizedLogValues(const std::string& engine, const std::string& text) {
    nlohmann::json values = nlohmann::json::object(), memory = nlohmann::json::object();
    std::int64_t shaderMessages = 0, loadErrors = 0;
    bool crash = false;
    const auto& rules = rulesFor(engine);
    std::size_t at = 0;
    while (at < text.size()) {
        const auto end = std::min(text.find('\n', at), text.size());
        std::string_view line(text.data() + at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() > kLineLimit) line = line.substr(0, kLineLimit);
        for (const auto& rule : rules) {
            if (!rule.contains.empty() && line.find(rule.contains) == std::string_view::npos) continue;
            std::match_results<std::string_view::const_iterator> m;
            if (!std::regex_search(line.begin(), line.end(), m, rule.pattern)) continue;
            if (rule.kind == "count") {
                (rule.id == "shader_messages" ? shaderMessages : loadErrors) += 1;
            } else if (rule.kind == "flag") {
                crash = true;
            } else if (rule.kind == "setting" && m.size() > 2) {
                if (memory.size() < 64) memory[m[1].str()] = std::stoll(m[2].str());
            } else if (rule.kind == "value") {
                for (std::size_t i = 0; i < rule.ids.size() && i + 1 < m.size(); ++i)
                    if (m[i + 1].matched && !values.contains(rule.ids[i])) values[rule.ids[i]] = m[i + 1].str();
            }
        }
    }
    nlohmann::json out{{"values", values}, {"counts", {{"shader_messages", shaderMessages}, {"load_errors", loadErrors}}},
                       {"crash", crash}};
    if (!memory.empty()) out["memory_setup"] = memory;
    return out;
}

std::optional<nlohmann::json> readEngineLog(const EngineFacts& facts, const LogFolders& folders, std::int64_t fromUnixMicros,
                                            std::int64_t toUnixMicros) {
    const auto path = engineLogPath(facts, folders);
    if (!path) return std::nullopt;
    nlohmann::json out{{"engine", facts.engine}};
    const auto status = [&](const char* s) {
        out["status"] = s;
        return out;
    };
    // Shared fully: a launcher or the game may still hold it.
    Handle file{CreateFileW(path->c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.h == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return status(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "not_written" : "unreadable");
    }
    FILETIME written{};
    LARGE_INTEGER size{};
    if (!GetFileTime(file.h, nullptr, nullptr, &written) || !GetFileSizeEx(file.h, &size)) return status("unreadable");
    const std::int64_t ticks = (static_cast<std::int64_t>(written.dwHighDateTime) << 32) | written.dwLowDateTime;
    const std::int64_t modified = (ticks - 116'444'736'000'000'000LL) / 10;
    if (modified < fromUnixMicros || modified > toUnixMicros) return status("not_this_run");
    const std::int64_t length = std::min<std::int64_t>(size.QuadPart, kTailBytes);
    LARGE_INTEGER start{};
    start.QuadPart = size.QuadPart - length;
    if (!SetFilePointerEx(file.h, start, nullptr, FILE_BEGIN)) return status("unreadable");
    std::string text(static_cast<std::size_t>(length), '\0');
    std::size_t got = 0;
    while (got < text.size()) {
        DWORD n = 0;
        if (!ReadFile(file.h, text.data() + got, static_cast<DWORD>(text.size() - got), &n, nullptr)) return status("unreadable");
        if (n == 0) break;
        got += n;
    }
    text.resize(got);
    if (start.QuadPart > 0)   // the first line is cut in half
        if (const auto newline = text.find('\n'); newline != std::string::npos) text.erase(0, newline + 1);
    out.update(recognizedLogValues(facts.engine, text));
    return status("ok");
}

}  // namespace ludoris::inspection::engine
