#pragma once
// Export redaction (DB1): strips absolute paths, GPU UUIDs, disk/memory serials and user/computer names.
// Keeps model IDs and opaque session IDs. Pure functions; no I/O except RedactionContext::fromEnvironment().
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace ludoris::storage {

struct RedactionContext {
    std::vector<std::string> userNames;       // replaced with "[user]" wherever they appear in text
    std::vector<std::string> computerNames;   // replaced with "[computer]"
    bool includePaths = false;                // explicit opt-in (privacy.include_paths_in_exports)

    // Reads the current user and computer names from the environment (USERNAME, COMPUTERNAME).
    static RedactionContext fromEnvironment(bool includePaths);
};

struct RedactionReport {
    int pathsRedacted = 0;
    int identifiersRedacted = 0;   // serials, UUIDs
    int namesRedacted = 0;         // user/computer names
};
void to_json(nlohmann::json& j, const RedactionReport& r);

nlohmann::json redactJson(const nlohmann::json& in, const RedactionContext& ctx, RedactionReport* report = nullptr);
std::string redactText(const std::string& in, const RedactionContext& ctx, RedactionReport* report = nullptr);

// "C:\Games\Foo\foo.exe" -> "[path:executable]/foo.exe"; used for path-valued fields.
std::string pathCategoryAndName(const std::string& path);
bool looksLikeAbsolutePath(const std::string& s);

}  // namespace ludoris::storage
