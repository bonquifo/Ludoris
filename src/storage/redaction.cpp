#include "redaction.h"

#include <windows.h>

#include <algorithm>
#include <cctype>

namespace ludoris::storage {

void to_json(nlohmann::json& j, const RedactionReport& r) {
    j = nlohmann::json{{"pathsRedacted", r.pathsRedacted}, {"identifiersRedacted", r.identifiersRedacted},
                       {"namesRedacted", r.namesRedacted}};
}

namespace {

std::string normalizeKey(const std::string& key) {
    std::string out;
    for (unsigned char c : key)
        if (c != '_' && c != '-' && c != ' ') out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool isIdentifierKey(const std::string& nk) {
    return endsWith(nk, "serial") || endsWith(nk, "serialnumber") || nk == "uuid" || endsWith(nk, "uuid") ||
           nk == "username" || nk == "computername" || nk == "machinename" || nk == "hostname" || nk == "useraccount" ||
           nk == "windowsuser" || nk == "userprofile";
}

bool isPathKey(const std::string& nk) {
    return nk == "path" || endsWith(nk, "path") || nk == "folder" || nk == "directory" || endsWith(nk, "directory") ||
           endsWith(nk, "folder") || nk == "installdir" || nk == "datadir";
}

bool isDriveRoot(const std::string& s, std::size_t i) {
    return i + 2 < s.size() && std::isalpha(static_cast<unsigned char>(s[i])) && s[i + 1] == ':' && (s[i + 2] == '\\' || s[i + 2] == '/');
}

bool isPathTerminator(char c) {
    return std::isspace(static_cast<unsigned char>(c)) || c == '"' || c == '\'' || c == '<' || c == '>' || c == '|' || c == '*' ||
           c == '?' || c == ',' || c == ';';
}

struct Span {
    std::size_t begin;
    std::size_t end;
    bool isPath;
};

// Splits text into path spans (drive-letter or UNC paths) and other spans.
std::vector<Span> splitPaths(const std::string& s) {
    std::vector<Span> spans;
    std::size_t i = 0;
    std::size_t plainStart = 0;
    while (i < s.size()) {
        const bool boundary = i == 0 || !std::isalnum(static_cast<unsigned char>(s[i - 1]));
        const bool unc = s.compare(i, 2, "\\\\") == 0 && i + 2 < s.size() && s[i + 2] != '\\';
        if (boundary && (isDriveRoot(s, i) || unc)) {
            if (i > plainStart) spans.push_back({plainStart, i, false});
            std::size_t j = i;
            while (j < s.size() && !isPathTerminator(s[j])) ++j;
            // Trailing sentence punctuation is not part of the path.
            while (j > i + 3 && (s[j - 1] == '.' || s[j - 1] == ':' || s[j - 1] == ')')) --j;
            spans.push_back({i, j, true});
            i = plainStart = j;
        } else {
            ++i;
        }
    }
    if (plainStart < s.size()) spans.push_back({plainStart, s.size(), false});
    return spans;
}

std::string lowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string replaceName(const std::string& text, const std::string& name, const std::string& token, int& count) {
    if (name.size() < 2) return text;
    const std::string lt = lowerCopy(text);
    const std::string ln = lowerCopy(name);
    std::string out;
    std::size_t pos = 0;
    for (;;) {
        const auto hit = lt.find(ln, pos);
        if (hit == std::string::npos) break;
        out.append(text, pos, hit - pos);
        out += token;
        pos = hit + name.size();
        ++count;
    }
    out.append(text, pos, std::string::npos);
    return out;
}

std::string redactNames(std::string text, const RedactionContext& ctx, RedactionReport* report) {
    int count = 0;
    // Computer names first: a user name may be a prefix of the computer name (ALICE / ALICE-PC).
    for (const auto& n : ctx.computerNames) text = replaceName(text, n, "[computer]", count);
    for (const auto& n : ctx.userNames) text = replaceName(text, n, "[user]", count);
    if (report) report->namesRedacted += count;
    return text;
}

}  // namespace

bool looksLikeAbsolutePath(const std::string& s) {
    return isDriveRoot(s, 0) || s.compare(0, 2, "\\\\") == 0;
}

std::string pathCategoryAndName(const std::string& path) {
    std::string p = path;
    while (!p.empty() && (p.back() == '\\' || p.back() == '/')) p.pop_back();
    const auto slash = p.find_last_of("\\/");
    const std::string name = slash == std::string::npos ? p : p.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    std::string category = "folder";
    if (dot != std::string::npos && dot + 1 < name.size()) {
        const std::string ext = lowerCopy(name.substr(dot + 1));
        category = ext == "exe" ? "executable" : "file";
    }
    return "[path:" + category + "]/" + name;
}

RedactionContext RedactionContext::fromEnvironment(bool includePaths) {
    RedactionContext ctx;
    ctx.includePaths = includePaths;
    wchar_t buf[512];
    DWORD n = GetEnvironmentVariableW(L"USERNAME", buf, 512);
    if (n > 0 && n < 512) {
        const int len = WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), s.data(), len, nullptr, nullptr);
        ctx.userNames.push_back(s);
    }
    n = GetEnvironmentVariableW(L"COMPUTERNAME", buf, 512);
    if (n > 0 && n < 512) {
        const int len = WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(len), '\0');
        WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), s.data(), len, nullptr, nullptr);
        ctx.computerNames.push_back(s);
    }
    return ctx;
}

std::string redactText(const std::string& in, const RedactionContext& ctx, RedactionReport* report) {
    std::string out;
    for (const Span& span : splitPaths(in)) {
        const std::string part = in.substr(span.begin, span.end - span.begin);
        if (span.isPath) {
            if (ctx.includePaths) {
                out += part;
            } else {
                out += pathCategoryAndName(part);
                if (report) ++report->pathsRedacted;
            }
        } else {
            out += redactNames(part, ctx, report);
        }
    }
    return out;
}

nlohmann::json redactJson(const nlohmann::json& in, const RedactionContext& ctx, RedactionReport* report) {
    if (in.is_object()) {
        nlohmann::json out = nlohmann::json::object();
        for (auto it = in.begin(); it != in.end(); ++it) {
            const std::string nk = normalizeKey(it.key());
            if (isIdentifierKey(nk) && !it.value().is_null()) {
                out[it.key()] = "[redacted]";
                if (report) ++report->identifiersRedacted;
            } else if (isPathKey(nk) && it.value().is_string() && !ctx.includePaths) {
                const std::string s = it.value().get<std::string>();
                if (looksLikeAbsolutePath(s)) {
                    out[it.key()] = pathCategoryAndName(s);
                    if (report) ++report->pathsRedacted;
                } else {
                    out[it.key()] = redactJson(it.value(), ctx, report);
                }
            } else {
                out[it.key()] = redactJson(it.value(), ctx, report);
            }
        }
        return out;
    }
    if (in.is_array()) {
        nlohmann::json out = nlohmann::json::array();
        for (const auto& v : in) out.push_back(redactJson(v, ctx, report));
        return out;
    }
    if (in.is_string()) return redactText(in.get<std::string>(), ctx, report);
    return in;
}

}  // namespace ludoris::storage
