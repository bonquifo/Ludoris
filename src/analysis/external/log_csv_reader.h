#pragma once
// Internal: incremental CSV record reader for external frame logs. Bytes may arrive in arbitrary pieces; the records are
// identical to parsing the whole buffer. Handles CRLF/LF, quoted cells (with "" escapes, embedded commas and line breaks)
// and skips blank lines. A record longer than the limit is discarded (counted) and the reader resynchronizes at the next
// line feed. A record that is not terminated by a line feed at end of input is reported by takeTail(), never as a row.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::analysis::external::detail {

class LogCsvReader {
public:
    using Sink = std::function<void(std::span<const std::string>)>;

    explicit LogCsvReader(std::size_t maxRecordBytes) : maxRecordBytes_(maxRecordBytes) {}

    void feed(std::string_view bytes, const Sink& onRecord);
    // End of input: a record whose CR was seen but not its LF is complete and is emitted.
    void finish(const Sink& onRecord);

    struct Tail {
        bool present = false;     // an unterminated, non-empty record was pending
        bool usable = false;      // ...and it was not inside an open quote
        std::vector<std::string> cells;
    };
    Tail takeTail();

    std::uint64_t oversizedRecords() const { return oversized_; }

private:
    enum class State { FieldStart, Unquoted, Quoted, QuoteInQuoted, Skipping };
    void step(char c, const Sink& onRecord);
    void endField();
    void endRecord(const Sink& onRecord);
    bool append(char c);

    std::size_t maxRecordBytes_;
    State state_ = State::FieldStart;
    bool pendingCr_ = false;
    std::string field_;
    std::vector<std::string> cells_;   // reused between records
    std::size_t count_ = 0;
    std::size_t recordBytes_ = 0;
    std::uint64_t oversized_ = 0;
};

}  // namespace ludoris::analysis::external::detail
