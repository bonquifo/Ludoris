#include "log_csv_reader.h"

namespace ludoris::analysis::external::detail {

void LogCsvReader::feed(std::string_view bytes, const Sink& onRecord) {
    for (const char c : bytes) step(c, onRecord);
}

void LogCsvReader::endField() {
    if (count_ == cells_.size()) cells_.emplace_back();
    cells_[count_].swap(field_);
    ++count_;
    field_.clear();
}

void LogCsvReader::endRecord(const Sink& onRecord) {
    endField();
    const bool blank = count_ == 1 && cells_[0].empty();
    if (!blank) onRecord(std::span<const std::string>(cells_.data(), count_));
    count_ = 0;
    state_ = State::FieldStart;
    recordBytes_ = 0;
}

bool LogCsvReader::append(char c) {
    field_.push_back(c);
    if (++recordBytes_ > maxRecordBytes_) {
        ++oversized_;
        state_ = State::Skipping;
        count_ = 0;
        field_.clear();
        pendingCr_ = false;
        return false;
    }
    return true;
}

void LogCsvReader::step(char c, const Sink& onRecord) {
    if (state_ == State::Skipping) {
        if (c == '\n') {
            state_ = State::FieldStart;
            count_ = 0;
            field_.clear();
            recordBytes_ = 0;
            pendingCr_ = false;
        }
        return;
    }
    if (pendingCr_) {
        pendingCr_ = false;
        if (c == '\n') {
            endRecord(onRecord);
            return;
        }
        if (!append('\r')) return;
        if (state_ == State::FieldStart) state_ = State::Unquoted;
    }
    switch (state_) {
        case State::FieldStart:
        case State::Unquoted:
            if (c == '"' && state_ == State::FieldStart) {
                state_ = State::Quoted;
            } else if (c == ',') {
                endField();
                state_ = State::FieldStart;
            } else if (c == '\n') {
                endRecord(onRecord);
            } else if (c == '\r') {
                pendingCr_ = true;
            } else if (append(c)) {
                state_ = State::Unquoted;
            }
            break;
        case State::Quoted:
            if (c == '"') {
                state_ = State::QuoteInQuoted;
            } else {
                append(c);
            }
            break;
        case State::QuoteInQuoted:
            if (c == '"') {
                if (append('"')) state_ = State::Quoted;
            } else if (c == ',') {
                endField();
                state_ = State::FieldStart;
            } else if (c == '\n') {
                endRecord(onRecord);
            } else if (c == '\r') {
                pendingCr_ = true;
                state_ = State::Unquoted;
            } else if (append(c)) {
                state_ = State::Unquoted;
            }
            break;
        case State::Skipping: break;
    }
}

void LogCsvReader::finish(const Sink& onRecord) {
    if (pendingCr_ && state_ != State::Quoted && state_ != State::Skipping) {
        pendingCr_ = false;
        endRecord(onRecord);
    }
}

LogCsvReader::Tail LogCsvReader::takeTail() {
    Tail tail;
    if (state_ == State::Skipping) {   // already counted as oversized
        state_ = State::FieldStart;
        count_ = 0;
        field_.clear();
        return tail;
    }
    const bool pending = !(state_ == State::FieldStart && field_.empty() && count_ == 0);
    if (pending) {
        tail.present = true;
        if (state_ != State::Quoted) {
            endField();
            const bool blank = count_ == 1 && cells_[0].empty();
            if (!blank) {
                tail.usable = true;
                tail.cells.assign(cells_.begin(), cells_.begin() + static_cast<std::ptrdiff_t>(count_));
            } else {
                tail.present = false;
            }
        }
    }
    state_ = State::FieldStart;
    count_ = 0;
    field_.clear();
    pendingCr_ = false;
    recordBytes_ = 0;
    return tail;
}

}  // namespace ludoris::analysis::external::detail
