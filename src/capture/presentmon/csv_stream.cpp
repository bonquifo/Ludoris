#include "csv_stream.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

namespace ludoris::capture::presentmon {

void CsvStreamParser::feed(std::string_view bytes, const std::function<void(const Record&)>& onRecord) {
    for (const char c : bytes) {
        if (utf16_) return;
        if (seenBytes_ < 2) {
            firstTwo_[seenBytes_++] = static_cast<unsigned char>(c);
            if (seenBytes_ == 2 && firstTwo_[0] == 0xFF && firstTwo_[1] == 0xFE) {
                utf16_ = true;
                return;
            }
        }
        step(c, onRecord);
    }
}

void CsvStreamParser::endField() {
    record_.push_back(std::move(field_));
    field_.clear();
}

void CsvStreamParser::endRecord(const std::function<void(const Record&)>& onRecord) {
    endField();
    const bool blank = record_.size() == 1 && record_[0].empty();
    if (!blank) {
        ++recordsEmitted_;
        onRecord(record_);
    }
    record_.clear();
    state_ = State::FieldStart;
    recordBytes_ = 0;
}

void CsvStreamParser::step(char c, const std::function<void(const Record&)>& onRecord) {
    if (state_ == State::Skipping) {
        if (c == '\n') {
            state_ = State::FieldStart;
            record_.clear();
            field_.clear();
            recordBytes_ = 0;
            pendingCr_ = false;
        }
        return;
    }
    const auto append = [&](char ch) {
        field_.push_back(ch);
        if (++recordBytes_ > maxRecordBytes_) {
            ++oversized_;
            state_ = State::Skipping;
            record_.clear();
            field_.clear();
            pendingCr_ = false;
            return false;
        }
        return true;
    };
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

void CsvStreamParser::finish() {
    if (state_ != State::FieldStart || !field_.empty() || !record_.empty() || pendingCr_) ++discardedTail_;
    state_ = State::FieldStart;
    record_.clear();
    field_.clear();
    pendingCr_ = false;
    recordBytes_ = 0;
}

std::string trimCell(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return std::string(text);
}

bool isMissingCell(std::string_view text) {
    const std::string t = trimCell(text);
    if (t.empty()) return true;
    if (t.size() == 2 && (t[0] == 'N' || t[0] == 'n') && (t[1] == 'A' || t[1] == 'a')) return true;
    return false;
}

NumberCell parseNumberCell(std::string_view text) {
    NumberCell cell;
    if (isMissingCell(text)) return cell;
    const std::string t = trimCell(text);
    double v = 0.0;
    const auto res = std::from_chars(t.data(), t.data() + t.size(), v);
    if (res.ec != std::errc() || res.ptr != t.data() + t.size() || !std::isfinite(v)) {
        cell.kind = CellKind::Invalid;
        return cell;
    }
    cell.kind = CellKind::Number;
    cell.value = v;
    return cell;
}

std::optional<std::int64_t> parseInt64(std::string_view text) {
    const std::string t = trimCell(text);
    if (t.empty()) return std::nullopt;
    std::int64_t v = 0;
    const auto res = std::from_chars(t.data(), t.data() + t.size(), v);
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) return std::nullopt;
    return v;
}

std::optional<std::uint64_t> parseUint64(std::string_view text) {
    const std::string t = trimCell(text);
    if (t.empty()) return std::nullopt;
    std::uint64_t v = 0;
    std::from_chars_result res{};
    if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        res = std::from_chars(t.data() + 2, t.data() + t.size(), v, 16);
    } else {
        res = std::from_chars(t.data(), t.data() + t.size(), v);
    }
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) return std::nullopt;
    return v;
}

}  // namespace ludoris::capture::presentmon
