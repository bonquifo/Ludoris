#pragma once
// Ground-truth CSV written by the renderer: frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker
// Test-only; never read by production code. Rows are buffered and flushed about once a second and at close, so a
// killed renderer still leaves everything but the last second.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace ludoris::renderer {

struct GroundTruthRow {
    std::int64_t frame = 0;
    std::int64_t qpcBeforePresent = 0;
    std::int64_t qpcAfterPresent = 0;
    double cpuWorkMs = 0;  // measured main-thread busy time this frame (cpu-work + any hitch spin)
    std::string phase;
    std::string marker;    // ';'-separated events on this frame, may be empty
};

inline constexpr const char* kGroundTruthHeader = "frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker";

std::string csvEscape(std::string_view field);
std::string formatGroundTruthRow(const GroundTruthRow& row);

class GroundTruthWriter {
public:
    GroundTruthWriter() = default;
    GroundTruthWriter(const GroundTruthWriter&) = delete;
    GroundTruthWriter& operator=(const GroundTruthWriter&) = delete;
    ~GroundTruthWriter() { close(); }

    // Creates/truncates the file and writes the header. Returns false on I/O failure.
    bool open(const std::filesystem::path& path, std::int64_t qpcFrequency);
    bool isOpen() const { return file_ != nullptr; }
    void append(const GroundTruthRow& row);
    // Writes buffered rows if at least a second has passed since the last flush (or `force`).
    void flushIfDue(std::int64_t nowTicks, bool force = false);
    bool close();  // flushes; returns false if any write failed
    bool failed() const { return failed_; }
    std::int64_t rowsWritten() const { return rows_; }

private:
    std::FILE* file_ = nullptr;
    std::int64_t freq_ = 1;
    std::int64_t lastFlush_ = 0;
    std::int64_t rows_ = 0;
    std::string buffer_;
    bool failed_ = false;
};

}  // namespace ludoris::renderer
