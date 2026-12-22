#pragma once
// Interchange building blocks: RFC 4180 CSV with a spreadsheet-formula guard, HTML escaping, and import guards.
#include "../domain/result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ludoris::storage {

// ---- CSV ----
// A cell is text, a number or empty. Text is quoted per RFC 4180 and a leading = + - @ TAB CR is neutralized by a
// leading apostrophe (OWASP CSV injection guidance). Numbers are never guarded, so negative values stay numeric.
using CsvCell = std::variant<std::monostate, std::string, std::int64_t, double>;

std::string csvEscapeText(std::string_view text);
std::string csvFormatCell(const CsvCell& cell);

class CsvWriter {
public:
    explicit CsvWriter(std::ostream& out) : out_(out) {}
    void writeRow(const std::vector<CsvCell>& cells);   // CRLF line endings
private:
    std::ostream& out_;
};

// ---- HTML ----
std::string escapeHtmlText(std::string_view text);    // & < > " '  (control characters dropped)
std::string escapeHtmlAttribute(std::string_view text);   // text escapes plus ` and =

// ---- import guards ----
struct ImportLimits {
    std::int64_t maxBytes = 64LL * 1024 * 1024;
    int maxDepth = 64;
    std::size_t maxStringBytes = 1024 * 1024;
    std::size_t maxArrayItems = 5'000'000;
    std::size_t maxObjectKeys = 10'000;
    std::vector<std::string> allowedSchemas;          // exact "schema" strings accepted
};

Result<std::string> readBoundedFile(const std::filesystem::path& file, const ImportLimits& limits);
// Parses JSON enforcing depth/size limits during parsing (SAX pre-pass), never executing or following anything.
Result<nlohmann::json> parseBoundedJson(std::string_view text, const ImportLimits& limits);
// The document must be an object whose "schema" string is in limits.allowedSchemas.
Status requireAllowedSchema(const nlohmann::json& doc, const ImportLimits& limits);

// Strict field extraction with a JSON-pointer-like path in error messages.
class FieldReader {
public:
    FieldReader(const nlohmann::json& object, std::string path) : obj_(object), path_(std::move(path)) {}

    Result<std::string> str(const char* key, std::size_t maxLen, bool allowEmpty = false) const;
    Result<std::int64_t> integer(const char* key, std::int64_t lo, std::int64_t hi) const;
    Result<double> number(const char* key, double lo, double hi) const;   // finite values only
    Result<bool> boolean(const char* key) const;
    Result<std::string> uuid(const char* key) const;
    Result<std::optional<std::string>> optStr(const char* key, std::size_t maxLen) const;
    Result<std::optional<double>> optNumber(const char* key, double lo, double hi) const;
    Result<std::optional<std::int64_t>> optInteger(const char* key, std::int64_t lo, std::int64_t hi) const;
    Result<const nlohmann::json*> object(const char* key) const;
    Result<const nlohmann::json*> array(const char* key, std::size_t maxItems) const;
    template <class E>
    Result<E> enumValue(const char* key) const {
        auto s = str(key, 64);
        if (!s) return s.error();
        auto e = parseEnum<E>(s.value());
        if (!e) return fail(key, "is not an allowed value");
        return *e;
    }

private:
    Error fail(const char* key, const std::string& why) const;
    const nlohmann::json* field(const char* key) const;
    const nlohmann::json& obj_;
    std::string path_;
};

}  // namespace ludoris::storage
