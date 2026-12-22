#include "ground_truth.h"

#include <cstdio>
#include <share.h>

namespace ludoris::renderer {

std::string csvEscape(std::string_view field) {
    if (field.find_first_of(",\"\r\n") == std::string_view::npos) return std::string(field);
    std::string out = "\"";
    for (const char c : field) {
        if (c == '"') out += '"';
        out += c;
    }
    out += '"';
    return out;
}

std::string formatGroundTruthRow(const GroundTruthRow& r) {
    char head[160];
    std::snprintf(head, sizeof head, "%lld,%lld,%lld,%.3f,", static_cast<long long>(r.frame), static_cast<long long>(r.qpcBeforePresent),
                  static_cast<long long>(r.qpcAfterPresent), r.cpuWorkMs);
    return std::string(head) + csvEscape(r.phase) + "," + csvEscape(r.marker) + "\n";
}

bool GroundTruthWriter::open(const std::filesystem::path& path, std::int64_t qpcFrequency) {
    close();
    failed_ = false;
    rows_ = 0;
    freq_ = qpcFrequency > 0 ? qpcFrequency : 1;
    file_ = _wfsopen(path.c_str(), L"wb", _SH_DENYNO);  // readers may open it while the renderer runs
    if (!file_) {
        failed_ = true;
        return false;
    }
    buffer_ = std::string(kGroundTruthHeader) + "\n";
    flushIfDue(0, true);
    return !failed_;
}

void GroundTruthWriter::append(const GroundTruthRow& row) {
    if (!file_) return;
    buffer_ += formatGroundTruthRow(row);
    ++rows_;
}

void GroundTruthWriter::flushIfDue(std::int64_t nowTicks, bool force) {
    if (!file_) return;
    if (!force && nowTicks - lastFlush_ < freq_) return;
    lastFlush_ = nowTicks;
    if (!buffer_.empty()) {
        if (std::fwrite(buffer_.data(), 1, buffer_.size(), file_) != buffer_.size()) failed_ = true;
        buffer_.clear();
    }
    if (std::fflush(file_) != 0) failed_ = true;
}

bool GroundTruthWriter::close() {
    if (!file_) return !failed_;
    flushIfDue(0, true);
    if (std::fclose(file_) != 0) failed_ = true;
    file_ = nullptr;
    return !failed_;
}

}  // namespace ludoris::renderer
