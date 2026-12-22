#include "interchange.h"

#include "../domain/uuid.h"
#include "../platform/text.h"

#include <windows.h>

#include <charconv>
#include <cmath>
#include <fstream>

namespace ludoris::storage {

// ---------------- CSV ----------------

std::string csvEscapeText(std::string_view text) {
    std::string s(text);
    const bool guard = !s.empty() && (s[0] == '=' || s[0] == '+' || s[0] == '-' || s[0] == '@' || s[0] == '\t' || s[0] == '\r');
    if (guard) s.insert(s.begin(), '\'');
    const bool needsQuotes = guard || s.find_first_of(",\"\r\n") != std::string::npos || (!s.empty() && (s.front() == ' ' || s.back() == ' '));
    if (!needsQuotes) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string csvFormatCell(const CsvCell& cell) {
    if (std::holds_alternative<std::monostate>(cell)) return {};
    if (const auto* s = std::get_if<std::string>(&cell)) return csvEscapeText(*s);
    char buf[64];
    if (const auto* i = std::get_if<std::int64_t>(&cell)) {
        const auto r = std::to_chars(buf, buf + sizeof buf, *i);
        return std::string(buf, r.ptr);
    }
    const double d = std::get<double>(cell);
    if (!std::isfinite(d)) return {};   // NaN/Inf are missing values, never written as text
    const auto r = std::to_chars(buf, buf + sizeof buf, d);
    return std::string(buf, r.ptr);
}

void CsvWriter::writeRow(const std::vector<CsvCell>& cells) {
    bool first = true;
    for (const auto& c : cells) {
        if (!first) out_ << ',';
        first = false;
        out_ << csvFormatCell(c);
    }
    out_ << "\r\n";
}

// ---------------- HTML ----------------

namespace {
std::string escapeHtmlImpl(std::string_view text, bool attribute) {
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            case '`': out += attribute ? "&#96;" : "`"; break;
            case '=': out += attribute ? "&#61;" : "="; break;
            default:
                if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') break;   // drop other control characters
                if (c == 0x7F) break;
                out.push_back(ch);
        }
    }
    return out;
}
}  // namespace

std::string escapeHtmlText(std::string_view text) { return escapeHtmlImpl(text, false); }
std::string escapeHtmlAttribute(std::string_view text) { return escapeHtmlImpl(text, true); }

// ---------------- import guards ----------------

Result<std::string> readBoundedFile(const std::filesystem::path& file, const ImportLimits& limits) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "The import file was not found.", pathToUtf8(file));
    const auto size = std::filesystem::file_size(file, ec);
    if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "The import file could not be read.", ec.message());
    if (static_cast<std::int64_t>(size) > limits.maxBytes)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Storage, "The import file is too large.",
                         std::to_string(size) + " > " + std::to_string(limits.maxBytes));
    std::ifstream in(file, std::ios::binary);
    if (!in) return makeError(ErrorCode::Denied, Subsystem::Storage, "The import file could not be opened.", pathToUtf8(file));
    std::string data(static_cast<std::size_t>(size), '\0');
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (in.gcount() != static_cast<std::streamsize>(data.size()))
        return makeError(ErrorCode::IoError, Subsystem::Storage, "The import file could not be read completely.");
    return data;
}

namespace {
class LimitHandler : public nlohmann::json::json_sax_t {
public:
    explicit LimitHandler(const ImportLimits& l) : limits_(l) {}
    std::string violation;

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, const string_t&) override { return true; }
    bool string(string_t& v) override {
        if (v.size() > limits_.maxStringBytes) return fail("string too long");
        return true;
    }
    bool binary(binary_t&) override { return fail("binary values are not allowed"); }
    bool start_object(std::size_t) override { return enter(true); }
    bool key(string_t& k) override {
        if (k.size() > 1024) return fail("key too long");
        if (++counts_.back() > limits_.maxObjectKeys) return fail("too many keys in an object");
        return true;
    }
    bool end_object() override { counts_.pop_back(); kinds_.pop_back(); return true; }
    bool start_array(std::size_t) override { return enter(false); }
    bool end_array() override { counts_.pop_back(); kinds_.pop_back(); return true; }
    bool parse_error(std::size_t, const std::string&, const nlohmann::json::exception& e) override {
        violation = e.what();
        return false;
    }

private:
    bool enter(bool object) {
        if (static_cast<int>(counts_.size()) >= limits_.maxDepth) return fail("nesting too deep");
        counts_.push_back(0);
        kinds_.push_back(object);
        return true;
    }
    bool fail(const char* why) {
        if (violation.empty()) violation = why;
        return false;
    }
    const ImportLimits& limits_;
    std::vector<std::size_t> counts_;
    std::vector<bool> kinds_;
};
}  // namespace

Result<nlohmann::json> parseBoundedJson(std::string_view text, const ImportLimits& limits) {
    if (static_cast<std::int64_t>(text.size()) > limits.maxBytes)
        return makeError(ErrorCode::LimitExceeded, Subsystem::Storage, "The import data is too large.");
    LimitHandler handler(limits);
    if (!nlohmann::json::sax_parse(text, &handler, nlohmann::json::input_format_t::json, true))
        return makeError(ErrorCode::ParseError, Subsystem::Storage, "The import file is not valid or exceeds safety limits.",
                         handler.violation);
    auto doc = nlohmann::json::parse(text, nullptr, false);
    if (doc.is_discarded()) return makeError(ErrorCode::ParseError, Subsystem::Storage, "The import file is not valid JSON.");
    return doc;
}

Status requireAllowedSchema(const nlohmann::json& doc, const ImportLimits& limits) {
    if (!doc.is_object()) return makeError(ErrorCode::SchemaMismatch, Subsystem::Storage, "The import file is not a Ludoris export.");
    const auto it = doc.find("schema");
    if (it == doc.end() || !it->is_string())
        return makeError(ErrorCode::SchemaMismatch, Subsystem::Storage, "The import file does not declare a format version.");
    const std::string schema = it->get<std::string>();
    for (const auto& s : limits.allowedSchemas)
        if (s == schema) return Ok();
    return makeError(ErrorCode::UnsupportedFormat, Subsystem::Storage, "This export format version is not supported.", schema);
}

// ---------------- FieldReader ----------------

Error FieldReader::fail(const char* key, const std::string& why) const {
    return makeError(ErrorCode::ValidationFailed, Subsystem::Storage, "The import data is invalid: " + path_ + "." + key + " " + why + ".",
                     path_ + "." + key);
}

const nlohmann::json* FieldReader::field(const char* key) const {
    if (!obj_.is_object()) return nullptr;
    const auto it = obj_.find(key);
    return it == obj_.end() ? nullptr : &*it;
}

Result<std::string> FieldReader::str(const char* key, std::size_t maxLen, bool allowEmpty) const {
    const auto* f = field(key);
    if (!f || !f->is_string()) return fail(key, "must be text");
    const std::string& s = f->get_ref<const std::string&>();
    if (s.size() > maxLen) return fail(key, "is too long");
    if (s.empty() && !allowEmpty) return fail(key, "must not be empty");
    for (unsigned char c : s)
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') return fail(key, "contains control characters");
    if (toUtf8(fromUtf8(s)) != s) return fail(key, "is not valid UTF-8");
    return s;
}

Result<std::int64_t> FieldReader::integer(const char* key, std::int64_t lo, std::int64_t hi) const {
    const auto* f = field(key);
    if (!f || !(f->is_number_integer() || f->is_number_unsigned())) return fail(key, "must be a whole number");
    if (f->is_number_unsigned() && f->get<std::uint64_t>() > static_cast<std::uint64_t>(INT64_MAX)) return fail(key, "is out of range");
    const std::int64_t v = f->get<std::int64_t>();
    if (v < lo || v > hi) return fail(key, "is out of range");
    return v;
}

Result<double> FieldReader::number(const char* key, double lo, double hi) const {
    const auto* f = field(key);
    if (!f || !f->is_number()) return fail(key, "must be a number");
    const double v = f->get<double>();
    if (!std::isfinite(v) || v < lo || v > hi) return fail(key, "is out of range");
    return v;
}

Result<bool> FieldReader::boolean(const char* key) const {
    const auto* f = field(key);
    if (!f || !f->is_boolean()) return fail(key, "must be true or false");
    return f->get<bool>();
}

Result<std::string> FieldReader::uuid(const char* key) const {
    auto s = str(key, 36);
    if (!s) return s;
    if (!Uuid::parse(s.value())) return fail(key, "is not a valid identifier");
    return s;
}

Result<std::optional<std::string>> FieldReader::optStr(const char* key, std::size_t maxLen) const {
    const auto* f = field(key);
    if (!f || f->is_null()) return std::optional<std::string>{};
    auto s = str(key, maxLen, true);
    if (!s) return s.error();
    return std::optional<std::string>{s.value()};
}

Result<std::optional<double>> FieldReader::optNumber(const char* key, double lo, double hi) const {
    const auto* f = field(key);
    if (!f || f->is_null()) return std::optional<double>{};
    auto v = number(key, lo, hi);
    if (!v) return v.error();
    return std::optional<double>{v.value()};
}

Result<std::optional<std::int64_t>> FieldReader::optInteger(const char* key, std::int64_t lo, std::int64_t hi) const {
    const auto* f = field(key);
    if (!f || f->is_null()) return std::optional<std::int64_t>{};
    auto v = integer(key, lo, hi);
    if (!v) return v.error();
    return std::optional<std::int64_t>{v.value()};
}

Result<const nlohmann::json*> FieldReader::object(const char* key) const {
    const auto* f = field(key);
    if (!f || !f->is_object()) return fail(key, "must be an object");
    return f;
}

Result<const nlohmann::json*> FieldReader::array(const char* key, std::size_t maxItems) const {
    const auto* f = field(key);
    if (!f || !f->is_array()) return fail(key, "must be a list");
    if (f->size() > maxItems) return fail(key, "has too many items");
    return f;
}

}  // namespace ludoris::storage
