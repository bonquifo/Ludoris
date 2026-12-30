#include "settings_parse.h"

#include "../../platform/text.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace ludoris::inspection::settings {

namespace {

constexpr std::size_t kMaxDepth = 64;

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

std::string_view unquote(std::string_view s) {
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) return s.substr(1, s.size() - 2);
    return s;
}

void add(std::vector<KeyValue>& out, std::string_view section, std::string_view key, std::string_view value) {
    if (out.size() < kMaxPairs && !key.empty()) out.push_back({std::string(section), std::string(key), std::string(value)});
}

std::vector<KeyValue> parseIni(std::string_view text) {
    std::vector<KeyValue> out;
    std::string section;
    while (!text.empty() && out.size() < kMaxPairs) {
        const auto end = text.find('\n');
        const std::string_view line = trim(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.empty() || line.front() == ';' || line.front() == '#' || line.starts_with("//")) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = std::string(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = trim(line.substr(0, eq));
        // Unreal writes array edits as +Key, -Key and !Key; they are not single settings.
        if (key.empty() || key.front() == '+' || key.front() == '-' || key.front() == '!') continue;
        const std::string_view value = trim(line.substr(eq + 1));
        add(out, section, unquote(key), unquote(value));
        // Unreal games may keep a list of named values on one line: Key=(("Name", "Value"),("Other", "Value")).
        if (!value.starts_with("((")) continue;
        for (std::size_t at = value.find("(\""); at != std::string_view::npos && out.size() < kMaxPairs; at = value.find("(\"", at + 1)) {
            const auto nameEnd = value.find('"', at + 2);
            if (nameEnd == std::string_view::npos) break;
            const auto comma = value.find_first_not_of(' ', nameEnd + 1);
            if (comma == std::string_view::npos || value[comma] != ',') continue;
            const auto open = value.find_first_not_of(' ', comma + 1);
            if (open == std::string_view::npos || value[open] != '"') continue;
            const auto close = value.find('"', open + 1);
            if (close == std::string_view::npos) break;
            add(out, section, std::string(value.substr(at + 2, nameEnd - at - 2)), std::string(value.substr(open + 1, close - open - 1)));
        }
    }
    return out;
}

bool tooDeep(std::string_view text) {
    std::size_t depth = 0;
    bool inString = false, escaped = false;
    for (const char c : text) {
        if (inString) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') inString = false;
            continue;
        }
        if (c == '"') inString = true;
        else if (c == '{' || c == '[') {
            if (++depth > kMaxDepth) return true;
        } else if ((c == '}' || c == ']') && depth > 0) {
            --depth;
        }
    }
    return false;
}

void flatten(const nlohmann::json& node, const std::string& section, const std::string& key, std::vector<KeyValue>& out) {
    if (out.size() >= kMaxPairs) return;
    if (node.is_object()) {
        // A {"name": "...", "value": ...} pair, as some games write their options.
        if (node.contains("name") && node.at("name").is_string() && node.contains("value") && !node.at("value").is_structured()) {
            flatten(node.at("value"), section, node.at("name").get<std::string>(), out);
        }
        for (const auto& [k, v] : node.items()) flatten(v, key, k, out);
    } else if (node.is_array()) {
        for (const auto& v : node) {
            if (v.is_structured()) flatten(v, section, key, out);
        }
    } else if (node.is_string()) {
        add(out, section, key, node.get<std::string>());
    } else if (node.is_boolean() || node.is_number()) {
        add(out, section, key, node.dump());
    }
}

std::vector<KeyValue> parseJson(std::string_view text) {
    std::vector<KeyValue> out;
    if (tooDeep(text)) return out;
    const auto doc = nlohmann::json::parse(text, nullptr, false, true);   // no exceptions, comments allowed
    if (!doc.is_discarded()) flatten(doc, "", "", out);
    return out;
}

std::string decodeEntities(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    static constexpr std::pair<std::string_view, char> kEntities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    for (std::size_t i = 0; i < s.size();) {
        bool matched = false;
        if (s[i] == '&') {
            for (const auto& [name, c] : kEntities) {
                if (s.substr(i).starts_with(name)) {
                    out += c;
                    i += name.size();
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) out += s[i++];
    }
    return out;
}

bool nameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == ':';
}

// Just enough XML for settings files: <Key>value</Key>, attributes, and name/value attribute pairs. No DTD handling.
std::vector<KeyValue> parseXml(std::string_view t) {
    std::vector<KeyValue> out;
    std::vector<std::string> stack;
    std::size_t i = 0;
    const std::size_t n = t.size();
    while (i < n && out.size() < kMaxPairs) {
        const auto open = t.find('<', i);
        if (open == std::string_view::npos) break;
        i = open + 1;
        if (t.substr(i).starts_with("!--")) {
            const auto end = t.find("-->", i);
            i = end == std::string_view::npos ? n : end + 3;
            continue;
        }
        if (i < n && (t[i] == '?' || t[i] == '!')) {
            const auto end = t.find('>', i);
            i = end == std::string_view::npos ? n : end + 1;
            continue;
        }
        if (i < n && t[i] == '/') {
            const auto end = t.find('>', i);
            if (!stack.empty()) stack.pop_back();
            i = end == std::string_view::npos ? n : end + 1;
            continue;
        }
        std::size_t p = i;
        while (p < n && nameChar(t[p])) ++p;
        const std::string name(t.substr(i, p - i));
        if (name.empty()) continue;
        const std::string parent = stack.empty() ? "" : stack.back();

        std::string attrName, attrValue;
        bool selfClosing = false;
        while (p < n && t[p] != '>') {
            if (t[p] == '/') {
                selfClosing = true;
                ++p;
                continue;
            }
            if (!nameChar(t[p])) {
                ++p;
                continue;
            }
            std::size_t q = p;
            while (q < n && nameChar(t[q])) ++q;
            const std::string attr(t.substr(p, q - p));
            while (q < n && (t[q] == ' ' || t[q] == '\t' || t[q] == '\r' || t[q] == '\n')) ++q;
            if (q >= n || t[q] != '=') {
                p = q;
                continue;
            }
            ++q;
            while (q < n && (t[q] == ' ' || t[q] == '\t')) ++q;
            if (q >= n || (t[q] != '"' && t[q] != '\'')) {
                p = q;
                continue;
            }
            const char quote = t[q++];
            const auto end = t.find(quote, q);
            if (end == std::string_view::npos) {
                p = n;
                break;
            }
            const std::string value = decodeEntities(t.substr(q, end - q));
            const std::string l = lower(attr);
            if (l == "name" || l == "key" || l == "id") attrName = value;
            else if (l == "value" || l == "val") attrValue = value;
            add(out, name, attr, value);
            p = end + 1;
        }
        if (!attrName.empty() && !attrValue.empty()) add(out, parent, attrName, attrValue);
        i = p < n ? p + 1 : n;
        if (selfClosing) continue;

        // Text content directly inside this element, when it closes right after.
        const auto next = t.find('<', i);
        if (next != std::string_view::npos && t.substr(next).starts_with("</" + name)) {
            const std::string_view content = trim(t.substr(i, next - i));
            if (!content.empty()) add(out, parent, name, decodeEntities(content));
        }
        if (stack.size() < kMaxDepth) stack.push_back(name);
    }
    return out;
}

struct KeyRule {
    std::string_view key;
    SettingMeaning meaning;
};

// Exact keys, compared without case. Names a game may use for anything else (width, fullscreen) are only accepted inside
// a video section below.
constexpr KeyRule kKeys[] = {
    {"maxfps", SettingMeaning::FrameCap},            {"max_fps", SettingMeaning::FrameCap},
    {"fps_max", SettingMeaning::FrameCap},           {"fpsmax", SettingMeaning::FrameCap},
    {"fpslimit", SettingMeaning::FrameCap},          {"fps_limit", SettingMeaning::FrameCap},
    {"fpscap", SettingMeaning::FrameCap},            {"fps_cap", SettingMeaning::FrameCap},
    {"framelimit", SettingMeaning::FrameCap},        {"frame_limit", SettingMeaning::FrameCap},
    {"frameratecap", SettingMeaning::FrameCap},      {"framerate_cap", SettingMeaning::FrameCap},
    {"frameratelimit", SettingMeaning::FrameCap},    {"framerate_limit", SettingMeaning::FrameCap},
    {"maxframerate", SettingMeaning::FrameCap},      {"max_framerate", SettingMeaning::FrameCap},
    {"targetframerate", SettingMeaning::FrameCap},
    {"maxfpsbk", SettingMeaning::BackgroundCap},     {"maxbgfps", SettingMeaning::BackgroundCap},
    {"backgroundfps", SettingMeaning::BackgroundCap}, {"bgfpslimit", SettingMeaning::BackgroundCap},
    {"backgroundframeratelimit", SettingMeaning::BackgroundCap},
    {"background_framerate_limit", SettingMeaning::BackgroundCap},
    {"vsync", SettingMeaning::VSync},                {"busevsync", SettingMeaning::VSync},
    {"verticalsync", SettingMeaning::VSync},         {"vertical_sync", SettingMeaning::VSync},
    {"r.vsync", SettingMeaning::VSync},              {"enablevsync", SettingMeaning::VSync},
    {"ipresentinterval", SettingMeaning::VSync},
    {"refreshrate", SettingMeaning::RefreshRate},    {"refresh_rate", SettingMeaning::RefreshRate},
    {"fullscreenrefreshrate", SettingMeaning::RefreshRate}, {"irefreshrate", SettingMeaning::RefreshRate},
    {"windowmode", SettingMeaning::WindowMode},      {"window_mode", SettingMeaning::WindowMode},
    {"fullscreenmode", SettingMeaning::WindowMode},  {"preferredfullscreenmode", SettingMeaning::WindowMode},
    {"displaymode", SettingMeaning::WindowMode},     {"bfull screen", SettingMeaning::WindowMode},
    {"bborderless", SettingMeaning::WindowMode},
    {"screenmanager fullscreen mode", SettingMeaning::WindowMode},
    {"borderless_windowed_fullscreen", SettingMeaning::WindowMode},
    {"resolution_width", SettingMeaning::Width},     {"resolution_height", SettingMeaning::Height},
    {"upscale", SettingMeaning::Upscaler},           {"upscale_quality", SettingMeaning::UpscalerQuality},
    {"use_dynamic_resolution", SettingMeaning::DynamicResolution},
    {"resolutionsizex", SettingMeaning::Width},      {"reswidth", SettingMeaning::Width},
    {"resolutionwidth", SettingMeaning::Width},      {"screenwidth", SettingMeaning::Width},
    {"isize w", SettingMeaning::Width},              {"screenmanager resolution width", SettingMeaning::Width},
    {"resolutionsizey", SettingMeaning::Height},     {"resheight", SettingMeaning::Height},
    {"resolutionheight", SettingMeaning::Height},    {"screenheight", SettingMeaning::Height},
    {"isize h", SettingMeaning::Height},             {"screenmanager resolution height", SettingMeaning::Height},
    {"sg.resolutionquality", SettingMeaning::RenderScale}, {"renderscale", SettingMeaning::RenderScale},
    {"render_scale", SettingMeaning::RenderScale},   {"resolutionscale", SettingMeaning::RenderScale},
    {"screenpercentage", SettingMeaning::RenderScale}, {"r.screenpercentage", SettingMeaning::RenderScale},
    {"upscaler", SettingMeaning::Upscaler},          {"upscaling", SettingMeaning::Upscaler},
    {"upscalingmethod", SettingMeaning::Upscaler},   {"dlssmode", SettingMeaning::Upscaler},
    {"dlssquality", SettingMeaning::Upscaler},       {"fsrmode", SettingMeaning::Upscaler},
    {"xessmode", SettingMeaning::Upscaler},
    {"framegeneration", SettingMeaning::FrameGeneration}, {"framegen", SettingMeaning::FrameGeneration},
    {"dlssframegeneration", SettingMeaning::FrameGeneration},
    {"benableframegeneration", SettingMeaning::FrameGeneration},
    {"isframegenerationenabled", SettingMeaning::FrameGeneration},
    {"hwraytracingenabled", SettingMeaning::RayTracing},  {"activegraphicspreset", SettingMeaning::QualityPreset},
    {"raytracing", SettingMeaning::RayTracing},      {"ray_tracing", SettingMeaning::RayTracing},
    {"rtenabled", SettingMeaning::RayTracing},       {"benableraytracing", SettingMeaning::RayTracing},
    {"qualitypreset", SettingMeaning::QualityPreset}, {"quality_preset", SettingMeaning::QualityPreset},
    {"graphicspreset", SettingMeaning::QualityPreset}, {"graphicsquality", SettingMeaning::QualityPreset},
    {"overallquality", SettingMeaning::QualityPreset}, {"unitygraphicsquality", SettingMeaning::QualityPreset},
    {"busedynamicresolution", SettingMeaning::DynamicResolution},
    {"dynamicresolution", SettingMeaning::DynamicResolution},
    // Unreal's own switches, which players and games put in Engine.ini and Scalability.ini.
    {"t.maxfps", SettingMeaning::FrameCap},
    {"r.dynamicres.operationmode", SettingMeaning::DynamicResolution},
    {"r.dynamicglobalilluminationmethod", SettingMeaning::EngineOption},
    {"r.reflectionmethod", SettingMeaning::EngineOption},
    {"r.nanite", SettingMeaning::EngineOption},
    {"r.shadow.virtual.enable", SettingMeaning::EngineOption},
    {"r.raytracing", SettingMeaning::EngineOption},
    {"r.streaming.poolsize", SettingMeaning::EngineOption},
    {"r.shaderpipelinecache.enabled", SettingMeaning::EngineOption},
    {"r.ngx.dlss.enable", SettingMeaning::EngineOption},
    {"r.fidelityfx.fsr3.enabled", SettingMeaning::EngineOption},
    {"r.xess.enabled", SettingMeaning::EngineOption},
};

constexpr KeyRule kVideoSectionKeys[] = {
    {"width", SettingMeaning::Width}, {"height", SettingMeaning::Height}, {"fullscreen", SettingMeaning::WindowMode},
    {"refresh", SettingMeaning::RefreshRate}, {"vsyncenabled", SettingMeaning::VSync},
};

bool videoSection(std::string_view section) {
    const std::string s = lower(section);
    return s.find("video") != std::string::npos || s.find("display") != std::string::npos ||
           s.find("graphics") != std::string::npos || s.find("screen") != std::string::npos ||
           s.find("resolution") != std::string::npos;
}

}  // namespace

std::string decodeText(std::string_view bytes) {
    const auto utf16 = [&](bool bigEndian) {
        std::wstring wide((bytes.size() - 2) / 2, L'\0');
        for (std::size_t i = 0; i < wide.size(); ++i) {
            const auto a = static_cast<unsigned char>(bytes[2 + i * 2]);
            const auto b = static_cast<unsigned char>(bytes[3 + i * 2]);
            wide[i] = static_cast<wchar_t>(bigEndian ? (a << 8) | b : (b << 8) | a);
        }
        return toUtf8(wide);
    };
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE)
        return utf16(false);
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFE && static_cast<unsigned char>(bytes[1]) == 0xFF)
        return utf16(true);
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    return std::string(bytes);
}

TextFormat formatFor(const std::filesystem::path& file, std::string_view utf8) {
    const std::string ext = lower(pathToUtf8(file.extension()));
    if (ext == ".json") return TextFormat::Json;
    if (ext == ".xml") return TextFormat::Xml;
    if (ext == ".ini" || ext == ".cfg") return TextFormat::Ini;
    const std::string_view start = trim(utf8);
    if (start.starts_with("<")) return TextFormat::Xml;
    if (start.starts_with("{")) return TextFormat::Json;
    return TextFormat::Ini;
}

std::vector<KeyValue> parseSettings(std::string_view utf8, TextFormat format) {
    switch (format) {
        case TextFormat::Json: return parseJson(utf8);
        case TextFormat::Xml: return parseXml(utf8);
        case TextFormat::Ini: break;
    }
    return parseIni(utf8);
}

std::string sanitizeText(std::string_view utf8) {
    const std::wstring wide = fromUtf8(utf8);
    std::wstring out;
    for (std::size_t i = 0; i < wide.size() && out.size() < kMaxValueChars; ++i) {
        const wchar_t c = wide[i];
        const bool control = c < 0x20 || (c >= 0x7F && c <= 0x9F);
        const bool direction = c == 0x200E || c == 0x200F || c == 0x061C || (c >= 0x202A && c <= 0x202E) ||
                               (c >= 0x2066 && c <= 0x2069);
        if (control || direction) continue;
        if (c >= 0xD800 && c <= 0xDBFF) {   // keep surrogate pairs whole
            if (i + 1 >= wide.size() || out.size() + 2 > kMaxValueChars) break;
            out += c;
            out += wide[++i];
            continue;
        }
        out += c;
    }
    return std::string(trim(toUtf8(out)));
}

std::optional<SettingMeaning> meaningOf(std::string_view key, std::string_view section) {
    const std::string k = lower(trim(key));
    for (const auto& rule : kKeys) {
        if (rule.key == k) return rule.meaning;
    }
    // Unreal's scalability groups: sg.ShadowQuality and so on.
    if (k.starts_with("sg.") && k.ends_with("quality")) return SettingMeaning::QualityGroup;
    if (videoSection(section)) {
        for (const auto& rule : kVideoSectionKeys) {
            if (rule.key == k) return rule.meaning;
        }
    }
    return std::nullopt;
}

namespace {

// Some games keep a limit's number and its switch apart ("framerate_limit=240", "framerate_limit_enabled=false").
bool switchedOff(const std::vector<KeyValue>& pairs, const KeyValue& limit) {
    const std::string key = lower(trim(limit.key));
    const std::string wanted = key + "_enabled";
    // Some Unreal games name the switch "LimitFrameRate" beside "FrameRateLimit".
    const std::string other = key == "frameratelimit" ? "limitframerate" : wanted;
    bool off = false;
    for (const auto& pair : pairs) {
        const std::string name = lower(trim(pair.key));
        if (pair.section != limit.section || (name != wanted && name != other)) continue;
        const std::string v = lower(trim(pair.value));
        off = v == "false" || v == "off" || v == "no" || v == "0";
    }
    return off;
}

}  // namespace

std::vector<SettingItem> recognizedItems(const std::vector<KeyValue>& pairs) {
    std::vector<SettingItem> out;
    for (const auto& pair : pairs) {
        const auto meaning = meaningOf(pair.key, pair.section);
        if (!meaning) continue;
        SettingItem item{sanitizeText(pair.key), sanitizeText(pair.value), *meaning};
        if (item.key.empty() || item.value.empty()) continue;
        if ((*meaning == SettingMeaning::FrameCap || *meaning == SettingMeaning::BackgroundCap) && switchedOff(pairs, pair))
            item.value = "0";
        const std::string k = lower(item.key);
        const auto same = std::ranges::find_if(out, [&](const SettingItem& i) { return lower(i.key) == k; });
        if (same != out.end()) *same = std::move(item);
        else if (out.size() < kMaxItems) out.push_back(std::move(item));
    }
    return out;
}

}  // namespace ludoris::inspection::settings
