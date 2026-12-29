#pragma once
// Reads key/value pairs out of settings text (INI or key=value, JSON, XML) and keeps only recognized keys.
// All parsing is bounded and never executes anything from the file.
#include "settings_snapshot.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::inspection::settings {

enum class TextFormat { Ini, Json, Xml };

struct KeyValue {
    std::string section;   // INI section, JSON parent name or XML parent element
    std::string key;
    std::string value;
};

inline constexpr std::size_t kMaxSettingsBytes = 1024 * 1024;
inline constexpr std::size_t kMaxPairs = 20'000;
inline constexpr std::size_t kMaxItems = 100;

// Bytes to UTF-8: handles UTF-16 and UTF-8 byte order marks.
std::string decodeText(std::string_view bytes);
TextFormat formatFor(const std::filesystem::path& file, std::string_view utf8);
std::vector<KeyValue> parseSettings(std::string_view utf8, TextFormat format);

// Drops control and text direction characters, trims, and cuts at kMaxValueChars characters.
std::string sanitizeText(std::string_view utf8);
std::optional<SettingMeaning> meaningOf(std::string_view key, std::string_view section);
// Recognized pairs only; a later pair with the same key replaces an earlier one. At most kMaxItems.
std::vector<SettingItem> recognizedItems(const std::vector<KeyValue>& pairs);

}  // namespace ludoris::inspection::settings
