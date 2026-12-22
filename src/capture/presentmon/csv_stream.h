#pragma once
// B3.4: incremental CSV record reader for PresentMon's stdout (narrow text, CRLF) and the cell value parsers.
// Bytes may arrive in arbitrary pieces (down to one byte at a time); the result is identical to parsing the whole buffer.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture::presentmon {

class CsvStreamParser {
public:
    using Record = std::vector<std::string>;

    explicit CsvStreamParser(std::size_t maxRecordBytes = 1u << 20) : maxRecordBytes_(maxRecordBytes) {}

    // Feeds bytes; invokes `onRecord` once for each complete record. Fields are unquoted ("" becomes "), a quoted field
    // may contain commas and line breaks. Blank lines are skipped. A record longer than the limit is discarded.
    void feed(std::string_view bytes, const std::function<void(const Record&)>& onRecord);
    // End of stream: an unterminated trailing record is DISCARDED (a row cut off mid-field must never be trusted).
    void finish();

    std::uint64_t recordsEmitted() const { return recordsEmitted_; }
    std::uint64_t oversizedRecords() const { return oversized_; }
    std::uint64_t discardedTailRecords() const { return discardedTail_; }
    // The stream starts with a UTF-16LE byte order mark: stdout was not a pipe. Nothing is parsed after that.
    bool utf16Detected() const { return utf16_; }

private:
    void step(char c, const std::function<void(const Record&)>& onRecord);
    void endField();
    void endRecord(const std::function<void(const Record&)>& onRecord);

    enum class State { FieldStart, Unquoted, Quoted, QuoteInQuoted, Skipping };
    State state_ = State::FieldStart;
    bool pendingCr_ = false;
    Record record_;
    std::string field_;
    std::size_t recordBytes_ = 0;
    std::size_t maxRecordBytes_;
    std::uint64_t recordsEmitted_ = 0;
    std::uint64_t oversized_ = 0;
    std::uint64_t discardedTail_ = 0;
    std::uint64_t seenBytes_ = 0;
    unsigned char firstTwo_[2] = {0, 0};
    bool utf16_ = false;
};

// Cell parsing. Missing: "NA" (any case) or empty. Invalid: anything else that is not a finite number.
enum class CellKind { Missing, Number, Invalid };
struct NumberCell {
    CellKind kind = CellKind::Missing;
    double value = 0.0;
};
NumberCell parseNumberCell(std::string_view text);
bool isMissingCell(std::string_view text);
std::optional<std::int64_t> parseInt64(std::string_view text);     // decimal, optional leading '-'
std::optional<std::uint64_t> parseUint64(std::string_view text);   // decimal, or 0x-prefixed hex
std::string trimCell(std::string_view text);

}  // namespace ludoris::capture::presentmon
