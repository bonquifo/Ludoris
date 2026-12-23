#include "external_frame_log.h"

#include "log_csv_reader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <deque>
#include <functional>
#include <istream>
#include <memory>
#include <set>
#include <span>
#include <system_error>
#include <unordered_set>

namespace ludoris::analysis::external {

// ---------------------------------------------------------------------------------------------------------------------
// Format names and descriptions
// ---------------------------------------------------------------------------------------------------------------------

std::string_view formatName(ExternalLogFormat format) {
    switch (format) {
        case ExternalLogFormat::PresentMonV2Default: return "presentmon_v2_default";
        case ExternalLogFormat::PresentMonV1: return "presentmon_v1";
        case ExternalLogFormat::PresentMonV2Metrics: return "presentmon_v2_metrics";
        case ExternalLogFormat::FrameView: return "frameview";
    }
    return "unknown";
}

std::optional<ExternalLogFormat> parseFormatName(std::string_view name) {
    for (const auto f : {ExternalLogFormat::PresentMonV2Default, ExternalLogFormat::PresentMonV1,
                         ExternalLogFormat::PresentMonV2Metrics, ExternalLogFormat::FrameView}) {
        if (formatName(f) == name) return f;
    }
    return std::nullopt;
}

void to_json(nlohmann::json& j, ExternalLogFormat format) { j = std::string(formatName(format)); }

std::string describeFormat(ExternalLogFormat format) {
    switch (format) {
        case ExternalLogFormat::PresentMonV2Default:
            return "PresentMon 2.x default CSV (one row per display instance of a present). Columns are found by name. "
                   "app_present = MsBetweenPresents and app_frame = MsBetweenAppStart, one value per distinct present "
                   "(rows of one present, same SwapChainAddress and PresentId or, when PresentId is 0, start time, are collapsed; the first row is used). displayed = "
                   "MsBetweenDisplayChange of displayed rows only (MsUntilDisplayed NA means not displayed). TimeInQPC is "
                   "the present-start QPC tick count. NA or blank cells are missing; zero, negative or non-finite "
                   "durations are excluded and counted.";
        case ExternalLogFormat::PresentMonV1:
            return "PresentMon 1.x style CSV (Runtime column, Dropped column, QPCTime or TimeInSeconds). app_present = "
                   "MsBetweenPresents. displayed = MsBetweenDisplayChange of rows with Dropped = 0. There is no "
                   "app_frame domain. NA or blank cells are missing; zero, negative or non-finite durations are "
                   "excluded and counted.";
        case ExternalLogFormat::PresentMonV2Metrics:
            return "PresentMon 2.x --v2_metrics CSV (FrameTime, DisplayLatency, CPUStartQPC). app_frame = FrameTime, one "
                   "value per row (collapsed by PresentId when that column exists). app_present and displayed are not "
                   "available in this layout. A DisplayLatency of NA marks a frame that was not displayed.";
        case ExternalLogFormat::FrameView:
            return "NVIDIA FrameView per-frame log CSV (Application, GPU, CPU, Resolution, Runtime, Dropped, "
                   "TimeInSeconds, MsBetweenPresents, MsBetweenDisplayChange, MsPCLatency and sampled sensor "
                   "columns). app_present = MsBetweenPresents. displayed = MsBetweenDisplayChange of rows with "
                   "Dropped = 0; rows with Dropped = 1 are excluded. MsPCLatency is a separate series (NA outside "
                   "titles that support PC latency). Sampled sensor columns are recognized and ignored. There is no "
                   "app_frame domain.";
    }
    return {};
}

std::string describeFormat() {
    std::string out = "Supported external frame logs (read-only, parsed by column name, case-insensitive):\n";
    for (const auto f : {ExternalLogFormat::PresentMonV2Default, ExternalLogFormat::PresentMonV1,
                         ExternalLogFormat::PresentMonV2Metrics, ExternalLogFormat::FrameView}) {
        out += "- ";
        out += formatName(f);
        out += ": ";
        out += describeFormat(f);
        out += "\n";
    }
    out += "Rules: UTF-8 (with or without BOM) only; UTF-16 is rejected. Missing values stay missing and are never read as "
           "0. The three frame domains (app_frame, app_present, displayed) are never mixed.";
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------------------------------------------------

void to_json(nlohmann::json& j, const ExternalLogMetadata& m) {
    j = nlohmann::json::object();
    j["gpu"] = m.gpu ? nlohmann::json(*m.gpu) : nlohmann::json(nullptr);
    j["cpu"] = m.cpu ? nlohmann::json(*m.cpu) : nlohmann::json(nullptr);
    j["resolution"] = m.resolution ? nlohmann::json(*m.resolution) : nlohmann::json(nullptr);
    j["runtime"] = m.runtime ? nlohmann::json(*m.runtime) : nlohmann::json(nullptr);
}

void to_json(nlohmann::json& j, const ExternalLogReport& r) {
    j = nlohmann::json{{"format", r.format},
                       {"bytes_read", r.bytesRead},
                       {"column_count", r.columnCount},
                       {"rows_read", r.rowsRead},
                       {"rows_accepted", r.rowsAccepted},
                       {"parse_errors", r.parseErrors},
                       {"unreadable_cells", r.unreadableCells},
                       {"other_process_rows", r.otherProcessRows},
                       {"duplicate_rows", r.duplicateRows},
                       {"collapsed_display_instance_rows", r.collapsedDisplayInstanceRows},
                       {"dropped_rows", r.droppedRows},
                       {"unknown_display_status_rows", r.unknownDisplayStatusRows},
                       {"invalid_durations", r.invalidDurations},
                       {"invalid_timestamps", r.invalidTimestamps},
                       {"timestamp_regressions", r.timestampRegressions},
                       {"oversized_records", r.oversizedRecords},
                       {"truncated_tail_rows", r.truncatedTailRows},
                       {"streams", r.streams},
                       {"known_ignored_columns", r.knownIgnoredColumns},
                       {"unknown_column_count", r.unknownColumnCount},
                       {"utf8_bom_seen", r.utf8BomSeen},
                       {"na_cells", r.naCells},
                       {"invalid_durations_by_column", r.invalidDurationsByColumn},
                       {"unknown_columns", r.unknownColumns}};
}

namespace {

// ---------------------------------------------------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------------------------------------------------

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

bool looksPathLike(std::string_view s) {
    if (s.find('\\') != std::string_view::npos) return true;
    if (!s.empty() && s.front() == '/') return true;
    if (s.find(":/") != std::string_view::npos || s.find("//") != std::string_view::npos) return true;
    if (s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':') return true;
    return false;
}

// Printable ASCII only (anything else becomes '?'), trimmed, at most `maxLen` characters.
std::string asciiLabel(std::string_view s, std::size_t maxLen) {
    s = trim(s);
    std::string out;
    for (const char ch : s) {
        if (out.size() >= maxLen) break;
        const auto u = static_cast<unsigned char>(ch);
        out.push_back((u >= 0x20 && u < 0x7F) ? ch : '?');
    }
    return std::string(trim(out));
}

std::string applicationLabel(std::string_view raw) {
    raw = trim(raw);
    const auto cut = raw.find_last_of("\\/");
    if (cut != std::string_view::npos) raw.remove_prefix(cut + 1);
    return asciiLabel(raw, 64);
}

std::string columnNameLabel(std::string_view raw) {
    if (looksPathLike(trim(raw))) return "[path-like name]";
    return asciiLabel(raw, 64);
}

bool isMissingText(std::string_view raw) {
    const std::string_view t = trim(raw);
    if (t.empty()) return true;
    if (t.size() == 2 && (t[0] == 'N' || t[0] == 'n') && (t[1] == 'A' || t[1] == 'a')) return true;
    if (t.size() == 3 && (t[0] == 'N' || t[0] == 'n') && t[1] == '/' && (t[2] == 'A' || t[2] == 'a')) return true;
    return false;
}

struct NumberCell {
    enum class Kind { Missing, Number, NonFinite, Unreadable } kind = Kind::Missing;
    double value = 0.0;
};

NumberCell readNumber(std::string_view raw) {
    NumberCell cell;
    if (isMissingText(raw)) return cell;
    std::string_view t = trim(raw);
    if (t.size() > 1 && t.front() == '+' && (std::isdigit(static_cast<unsigned char>(t[1])) || t[1] == '.')) t.remove_prefix(1);
    double v = 0.0;
    const auto res = std::from_chars(t.data(), t.data() + t.size(), v);
    if (res.ec == std::errc::result_out_of_range && res.ptr == t.data() + t.size()) {
        cell.kind = NumberCell::Kind::NonFinite;
        return cell;
    }
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) {
        cell.kind = NumberCell::Kind::Unreadable;
        return cell;
    }
    if (!std::isfinite(v)) {
        cell.kind = NumberCell::Kind::NonFinite;
        return cell;
    }
    cell.kind = NumberCell::Kind::Number;
    cell.value = v;
    return cell;
}

std::optional<std::uint64_t> readUnsigned(std::string_view raw, bool allowHex) {
    const std::string_view t = trim(raw);
    if (t.empty()) return std::nullopt;
    std::uint64_t v = 0;
    std::from_chars_result res{};
    if (allowHex && t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        res = std::from_chars(t.data() + 2, t.data() + t.size(), v, 16);
    } else {
        res = std::from_chars(t.data(), t.data() + t.size(), v);
    }
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) return std::nullopt;
    return v;
}

std::optional<std::int64_t> readSigned(std::string_view raw) {
    const std::string_view t = trim(raw);
    if (t.empty()) return std::nullopt;
    std::int64_t v = 0;
    const auto res = std::from_chars(t.data(), t.data() + t.size(), v);
    if (res.ec != std::errc() || res.ptr != t.data() + t.size()) return std::nullopt;
    return v;
}

// ---------------------------------------------------------------------------------------------------------------------
// Column table. Every layout is read through the same logical columns; the layout only decides detection and which
// columns are mandatory.
// ---------------------------------------------------------------------------------------------------------------------

enum Col : std::size_t {
    kApplication,
    kProcessId,
    kSwapChain,
    kRuntime,
    kGpu,
    kCpu,
    kResolution,
    kTimeSeconds,
    kTimeQpc,
    kMsBetweenPresents,
    kMsBetweenDisplayChange,
    kMsUntilDisplayed,
    kMsBetweenAppStart,
    kMsPcLatency,
    kDropped,
    kPresentId,
    kVidPnSourceId,
    kLayerIndex,
    kColCount
};

struct ColSpec {
    Col col;
    const char* canonical;
    std::array<const char*, 3> aliases;   // lowercase; nullptr terminates
};

constexpr std::array<ColSpec, kColCount> kSpecs = {{
    {kApplication, "Application", {"application", nullptr, nullptr}},
    {kProcessId, "ProcessID", {"processid", nullptr, nullptr}},
    {kSwapChain, "SwapChainAddress", {"swapchainaddress", nullptr, nullptr}},
    {kRuntime, "Runtime", {"presentruntime", "runtime", nullptr}},
    {kGpu, "GPU", {"gpu", nullptr, nullptr}},
    {kCpu, "CPU", {"cpu", nullptr, nullptr}},
    {kResolution, "Resolution", {"resolution", nullptr, nullptr}},
    {kTimeSeconds, "TimeInSeconds", {"timeinseconds", nullptr, nullptr}},
    {kTimeQpc, "TimeInQPC", {"timeinqpc", "qpctime", "cpustartqpc"}},
    {kMsBetweenPresents, "MsBetweenPresents", {"msbetweenpresents", nullptr, nullptr}},
    {kMsBetweenDisplayChange, "MsBetweenDisplayChange", {"msbetweendisplaychange", nullptr, nullptr}},
    {kMsUntilDisplayed, "MsUntilDisplayed", {"msuntildisplayed", "displaylatency", nullptr}},
    {kMsBetweenAppStart, "MsBetweenAppStart", {"msbetweenappstart", "frametime", nullptr}},
    {kMsPcLatency, "MsPCLatency", {"mspclatency", nullptr, nullptr}},
    {kDropped, "Dropped", {"dropped", nullptr, nullptr}},
    {kPresentId, "PresentId", {"presentid", nullptr, nullptr}},
    {kVidPnSourceId, "VidPnSourceId", {"vidpnsourceid", nullptr, nullptr}},
    {kLayerIndex, "LayerIndex", {"layerindex", nullptr, nullptr}},
}};

// Documented columns of PresentMon / FrameView that this reader does not use (lowercase).
bool isKnownIgnored(const std::string& lower) {
    static const std::unordered_set<std::string> names = {
        "syncinterval", "presentflags", "allowstearing", "presentmode", "msinpresentapi", "msrenderpresentlatency",
        "render queue depth", "frame gen multiplier", "msbetweensimulationstart", "mscpubusy", "mscpuwait",
        "msgpulatency", "msgputime", "msgpubusy", "msgpuwait", "msanimationerror", "animationtime", "msflipdelay",
        "frametype", "cpubusy", "cpuwait", "gpulatency", "gputime", "gpubusy", "gpuwait", "videobusy", "displayedtime",
        "animationerror", "clicktophotonlatency", "msuntilrendercomplete", "msbetweeninputs", "msrenderpresentlatency",
        "displayed time", "inputtime", "mouseclicklatency", "cpustartqpc", "cpustarttime"};
    if (names.count(lower)) return true;
    // Sampled sensor columns: GPU<n>..., CPU..., NV Pwr, PCAT, Perf/W, battery.
    if (lower.size() > 3 && startsWith(lower, "gpu") && std::isdigit(static_cast<unsigned char>(lower[3]))) return true;
    if (lower.size() > 3 && startsWith(lower, "cpu")) return true;
    for (const char* prefix : {"nv pwr", "pcat", "perf/w", "battery", "current battery", "total battery", "tgp"}) {
        if (startsWith(lower, prefix)) return true;
    }
    return false;
}

constexpr std::size_t kDedupeWindow = 512;
constexpr std::size_t kPresentWindow = 8192;

struct StreamState {
    ExternalFrameSeries series;
    std::deque<std::string> dupOrder;
    std::unordered_set<std::string> dups;
    std::deque<std::string> presentOrder;
    std::unordered_set<std::string> presents;
    std::optional<double> lastSeconds;
    std::optional<std::int64_t> lastQpc;
};

struct RowTimes {
    double seconds = kMissingSeconds;
    std::int64_t qpc = kMissingQpc;
};

class Parser {
public:
    Parser(const ParseLimits& limits, const ParseOptions& options)
        : maxBytes_(std::min(limits.maxBytes, kHardMaxBytes)),
          maxRows_(std::min(limits.maxRows, kHardMaxRows)),
          maxColumns_(std::min(limits.maxColumns, kHardMaxColumns)),
          maxStreams_(std::min(limits.maxStreams, kHardMaxStreams)),
          maxUnknownListed_(limits.maxUnknownColumnsListed),
          options_(options),
          reader_(std::max<std::size_t>(limits.maxRecordBytes, 64)) {
        sink_ = [this](std::span<const std::string> row) { onRecord(row); };
        idx_.fill(-1);
    }

    bool feed(std::string_view chunk);   // false: stop feeding (a fatal error was recorded)
    Result<ExternalFrameLog> finish();

private:
    void fatal(ErrorCode code, std::string message, std::string detail = {}, std::string remediation = {}) {
        if (!fatal_) fatal_ = makeError(code, Subsystem::Analysis, std::move(message), std::move(detail), false, std::move(remediation));
    }
    void startNow();
    void onRecord(std::span<const std::string> row);
    void handleHeader(std::span<const std::string> row);
    void handleRow(std::span<const std::string> row);
    std::string_view text(std::span<const std::string> row, Col c) const {
        const auto i = idx_[c];
        return i < 0 ? std::string_view{} : std::string_view(row[static_cast<std::size_t>(i)]);
    }
    bool has(Col c) const { return idx_[c] >= 0; }
    void pushDuration(std::span<const std::string> row, Col c, TimedSeries& out, const RowTimes& t);

    std::uint64_t maxBytes_;
    std::uint64_t maxRows_;
    std::size_t maxColumns_;
    std::size_t maxStreams_;
    std::size_t maxUnknownListed_;
    ParseOptions options_;
    detail::LogCsvReader reader_;
    detail::LogCsvReader::Sink sink_;

    std::optional<Error> fatal_;
    bool started_ = false;
    std::string pending_;
    std::uint64_t bytes_ = 0;

    bool headerDone_ = false;
    std::size_t columnCount_ = 0;
    std::array<std::ptrdiff_t, kColCount> idx_{};
    ExternalLogFormat format_ = ExternalLogFormat::PresentMonV2Default;
    ExternalLogMetadata metadata_;
    ExternalLogReport report_;
    std::array<std::uint64_t, kColCount> naCounts_{};
    std::array<std::uint64_t, kColCount> invalidByColumn_{};
    std::map<StreamKey, StreamState> streams_;
};

bool Parser::feed(std::string_view chunk) {
    if (fatal_) return false;
    if (chunk.size() > maxBytes_ - std::min(bytes_, maxBytes_) ) {
        fatal(ErrorCode::LimitExceeded, "The log is larger than the supported maximum size.",
              "limit_bytes=" + std::to_string(maxBytes_));
        return false;
    }
    bytes_ += chunk.size();
    if (!started_) {
        pending_.append(chunk);
        if (pending_.size() < 4) return true;
        startNow();
        return !fatal_;
    }
    reader_.feed(chunk, sink_);
    return !fatal_;
}

void Parser::startNow() {
    started_ = true;
    std::string data = std::move(pending_);
    pending_.clear();
    std::string_view view = data;
    const auto b = [&](std::size_t i) { return static_cast<unsigned char>(view[i]); };
    // UTF-16 / UTF-32: a BOM, or ASCII text with interleaved NUL bytes (the header always starts with a letter).
    if (view.size() >= 2) {
        const bool bom = (b(0) == 0xFF && b(1) == 0xFE) || (b(0) == 0xFE && b(1) == 0xFF);
        const bool nulInterleaved = (b(0) != 0 && b(1) == 0) || (b(0) == 0 && b(1) != 0);
        if (bom || nulInterleaved) {
            fatal(ErrorCode::UnsupportedFormat,
                  "The file is UTF-16 encoded, which is not supported. Only UTF-8 CSV logs can be read.",
                  "encoding=utf16_or_utf32", "Save or export the log as UTF-8 and import it again.");
            return;
        }
    }
    if (view.size() >= 3 && b(0) == 0xEF && b(1) == 0xBB && b(2) == 0xBF) {
        report_.utf8BomSeen = true;
        view.remove_prefix(3);
    }
    reader_.feed(view, sink_);
}

void Parser::onRecord(std::span<const std::string> row) {
    if (fatal_) return;
    if (!headerDone_) {
        handleHeader(row);
    } else {
        handleRow(row);
    }
}

void Parser::handleHeader(std::span<const std::string> row) {
    if (reader_.oversizedRecords() > 0) {
        fatal(ErrorCode::LimitExceeded, "The header row is larger than the supported maximum record size.");
        return;
    }
    if (row.size() > maxColumns_) {
        fatal(ErrorCode::LimitExceeded, "The log has more columns than the supported maximum.",
              "columns=" + std::to_string(row.size()) + " limit=" + std::to_string(maxColumns_));
        return;
    }
    std::vector<std::string> lower;
    lower.reserve(row.size());
    for (const auto& name : row) lower.push_back(lowerAscii(trim(name)));
    std::unordered_set<std::string> names(lower.begin(), lower.end());
    const auto hasName = [&](const char* n) { return names.count(n) > 0; };

    const bool frameViewMarker = hasName("gpu") || hasName("cpu") || hasName("resolution") || hasName("mspclatency") ||
                                 hasName("render queue depth") || hasName("frame gen multiplier") ||
                                 hasName("msrenderpresentlatency") ||
                                 std::any_of(lower.begin(), lower.end(), [](const std::string& n) {
                                     return n.size() > 3 && startsWith(n, "gpu") && std::isdigit(static_cast<unsigned char>(n[3]));
                                 });
    if (hasName("frametime")) {
        format_ = ExternalLogFormat::PresentMonV2Metrics;
    } else if (hasName("dropped") && hasName("msbetweenpresents") && frameViewMarker) {
        format_ = ExternalLogFormat::FrameView;
    } else if ((hasName("runtime") || hasName("dropped")) && !hasName("presentruntime") && !hasName("msbetweenappstart") &&
               hasName("msbetweenpresents")) {
        format_ = ExternalLogFormat::PresentMonV1;
    } else if (hasName("presentruntime") || hasName("msbetweenappstart") || hasName("msbetweenpresents") ||
               hasName("timeinqpc") || hasName("msbetweendisplaychange")) {
        format_ = ExternalLogFormat::PresentMonV2Default;
    } else {
        fatal(ErrorCode::UnsupportedFormat,
              "The header does not match a supported frame log (PresentMon CSV or NVIDIA FrameView log).",
              "columns=" + std::to_string(row.size()),
              "Use a PresentMon CSV or a FrameView per-frame log (not the summary file).");
        return;
    }

    // Map columns by name; the first occurrence of a name wins.
    idx_.fill(-1);
    std::vector<bool> used(row.size(), false);
    for (const ColSpec& spec : kSpecs) {
        for (const char* alias : spec.aliases) {
            if (!alias) break;
            const auto it = std::find(lower.begin(), lower.end(), alias);
            if (it != lower.end()) {
                const auto pos = static_cast<std::size_t>(it - lower.begin());
                if (!used[pos]) {
                    idx_[spec.col] = static_cast<std::ptrdiff_t>(pos);
                    used[pos] = true;
                    break;
                }
            }
        }
    }

    std::vector<std::string> missing;
    const auto need = [&](Col c) {
        if (!has(c)) missing.emplace_back(kSpecs[c].canonical);
    };
    need(kProcessId);
    need(kSwapChain);
    switch (format_) {
        case ExternalLogFormat::FrameView:
            need(kMsBetweenPresents);
            need(kDropped);
            break;
        case ExternalLogFormat::PresentMonV1: need(kMsBetweenPresents); break;
        case ExternalLogFormat::PresentMonV2Metrics: need(kMsBetweenAppStart); break;
        case ExternalLogFormat::PresentMonV2Default:
            if (!has(kMsBetweenPresents) && !has(kMsBetweenAppStart) && !has(kMsBetweenDisplayChange))
                missing.emplace_back("MsBetweenPresents");
            break;
    }
    if (!missing.empty()) {
        std::string list;
        for (std::size_t i = 0; i < missing.size(); ++i) list += (i ? ", " : "") + missing[i];
        fatal(ErrorCode::SchemaMismatch,
              "The " + std::string(formatName(format_)) + " log is missing required columns: " + list + ".",
              "format=" + std::string(formatName(format_)) + " columns=" + std::to_string(row.size()),
              "Record the log again with the tool's default per-frame output.");
        return;
    }

    for (std::size_t i = 0; i < row.size(); ++i) {
        if (used[i]) continue;
        if (isKnownIgnored(lower[i])) {
            ++report_.knownIgnoredColumns;
        } else {
            ++report_.unknownColumnCount;
            if (report_.unknownColumns.size() < maxUnknownListed_) report_.unknownColumns.push_back(columnNameLabel(row[i]));
        }
    }
    columnCount_ = row.size();
    report_.format = format_;
    report_.columnCount = row.size();
    headerDone_ = true;
}

void Parser::pushDuration(std::span<const std::string> row, Col c, TimedSeries& out, const RowTimes& t) {
    const NumberCell cell = readNumber(text(row, c));
    switch (cell.kind) {
        case NumberCell::Kind::Missing: return;   // counted as NA by the caller
        case NumberCell::Kind::Unreadable: ++report_.unreadableCells; return;
        case NumberCell::Kind::NonFinite: break;
        case NumberCell::Kind::Number: break;
    }
    if (cell.kind == NumberCell::Kind::NonFinite || !(cell.value > 0.0)) {
        ++report_.invalidDurations;
        ++invalidByColumn_[c];
        return;
    }
    out.valuesMs.push_back(cell.value);
    if (has(kTimeSeconds)) out.timeSeconds.push_back(t.seconds);
    if (has(kTimeQpc)) out.timeQpc.push_back(t.qpc);
}

void Parser::handleRow(std::span<const std::string> row) {
    if (++report_.rowsRead > maxRows_) {
        fatal(ErrorCode::LimitExceeded, "The log has more rows than the supported maximum.",
              "limit_rows=" + std::to_string(maxRows_));
        return;
    }
    if (row.size() != columnCount_) {
        ++report_.parseErrors;
        return;
    }
    const auto pid = readUnsigned(text(row, kProcessId), false);
    const auto chain = readUnsigned(text(row, kSwapChain), true);
    if (!pid || !chain) {
        ++report_.parseErrors;
        return;
    }
    if (options_.targetProcessId && *pid != *options_.targetProcessId) {
        ++report_.otherProcessRows;
        return;
    }
    const StreamKey key{*pid, *chain};
    auto it = streams_.find(key);
    if (it == streams_.end()) {
        if (streams_.size() >= maxStreams_) {
            fatal(ErrorCode::LimitExceeded, "The log has more distinct swap chains than the supported maximum.",
                  "limit_streams=" + std::to_string(maxStreams_));
            return;
        }
        it = streams_.emplace(key, StreamState{}).first;
        it->second.series.key = key;
    }
    StreamState& st = it->second;
    ++report_.rowsAccepted;
    ++st.series.rows;

    for (std::size_t c = 0; c < kColCount; ++c) {
        if (c == kProcessId || c == kSwapChain || idx_[c] < 0) continue;
        if (isMissingText(text(row, static_cast<Col>(c)))) ++naCounts_[c];
    }

    // PresentId identifies a present only when it is not zero: PresentMon 2.x writes 0 on every row of an ordinary flip-model
    // capture, so a zero id says nothing and the present-start time has to tell presents apart.
    const auto presentId = has(kPresentId) ? readUnsigned(text(row, kPresentId), false) : std::nullopt;
    const bool usableId = presentId && *presentId != 0;

    // Duplicate rows: the same present reported twice with identical display data.
    std::string dupKey;
    if (usableId) {
        dupKey.append(trim(text(row, kPresentId)));
        for (const Col c : {kMsUntilDisplayed, kMsBetweenDisplayChange, kVidPnSourceId, kLayerIndex}) {
            dupKey.push_back('|');
            dupKey.append(trim(text(row, c)));
        }
    } else if ((has(kTimeSeconds) || has(kTimeQpc)) && has(kMsBetweenPresents)) {
        dupKey.append("t:");
        dupKey.append(trim(text(row, kTimeSeconds)));
        dupKey.push_back('|');
        dupKey.append(trim(text(row, kTimeQpc)));
        dupKey.push_back('|');
        dupKey.append(trim(text(row, kMsBetweenPresents)));
        dupKey.push_back('|');
        dupKey.append(trim(text(row, kMsBetweenDisplayChange)));
        for (const Col c : {kMsUntilDisplayed, kVidPnSourceId, kLayerIndex}) {
            dupKey.push_back('|');
            dupKey.append(trim(text(row, c)));
        }
    }
    if (!dupKey.empty()) {
        if (st.dups.count(dupKey)) {
            ++report_.duplicateRows;
            return;
        }
        st.dups.insert(dupKey);
        st.dupOrder.push_back(std::move(dupKey));
        if (st.dupOrder.size() > kDedupeWindow) {
            st.dups.erase(st.dupOrder.front());
            st.dupOrder.pop_front();
        }
    }

    // Labels and metadata (first usable value wins).
    if (st.series.application.empty() && has(kApplication) && !isMissingText(text(row, kApplication)))
        st.series.application = applicationLabel(text(row, kApplication));
    const auto meta = [&](Col c, std::optional<std::string>& slot) {
        if (slot || !has(c) || isMissingText(text(row, c))) return;
        const std::string_view raw = trim(text(row, c));
        if (looksPathLike(raw)) return;
        std::string label = asciiLabel(raw, 96);
        if (!label.empty()) slot = std::move(label);
    };
    meta(kGpu, metadata_.gpu);
    meta(kCpu, metadata_.cpu);
    meta(kResolution, metadata_.resolution);
    meta(kRuntime, metadata_.runtime);

    // Timestamps (present start). Missing stays missing; unusable values are counted.
    RowTimes times;
    if (has(kTimeSeconds)) {
        const NumberCell cell = readNumber(text(row, kTimeSeconds));
        if (cell.kind == NumberCell::Kind::Number && cell.value >= 0.0) {
            times.seconds = cell.value;
        } else if (cell.kind != NumberCell::Kind::Missing) {
            ++report_.invalidTimestamps;
        }
    }
    if (has(kTimeQpc)) {
        const auto q = readSigned(text(row, kTimeQpc));
        if (q && *q >= 0) {
            times.qpc = *q;
        } else if (!isMissingText(text(row, kTimeQpc))) {
            ++report_.invalidTimestamps;
        }
    }

    // Display-instance collapse: rows of one present are one present for the app domains. The present is identified by
    // PresentId, or, when the id is zero, by its start time; without either, no rows are collapsed.
    bool firstOfPresent = true;
    std::string presentKey;
    if (usableId) {
        presentKey = std::to_string(*presentId);
    } else if (presentId) {
        const auto seconds = has(kTimeSeconds) && !isMissingText(text(row, kTimeSeconds)) ? trim(text(row, kTimeSeconds)) : std::string_view{};
        if (times.qpc != kMissingQpc || !seconds.empty()) {
            presentKey = "t:" + std::to_string(times.qpc) + "|";
            presentKey.append(seconds);
        }
    }
    if (!presentKey.empty()) {
        if (st.presents.count(presentKey)) {
            firstOfPresent = false;
            ++report_.collapsedDisplayInstanceRows;
        } else {
            st.presents.insert(presentKey);
            st.presentOrder.push_back(std::move(presentKey));
            if (st.presentOrder.size() > kPresentWindow) {
                st.presents.erase(st.presentOrder.front());
                st.presentOrder.pop_front();
            }
        }
    }

    // Displayed / dropped status.
    enum class Display { Displayed, Dropped, Unknown } status = Display::Unknown;
    if (has(kDropped)) {
        const NumberCell d = readNumber(text(row, kDropped));
        if (d.kind == NumberCell::Kind::Number && d.value == 1.0) status = Display::Dropped;
        else if (d.kind == NumberCell::Kind::Number && d.value == 0.0) status = Display::Displayed;
    } else {
        const Col probe = has(kMsUntilDisplayed) ? kMsUntilDisplayed : kMsBetweenDisplayChange;
        if (has(probe)) {
            const NumberCell d = readNumber(text(row, probe));
            if (d.kind == NumberCell::Kind::Missing) status = Display::Dropped;
            else if (d.kind != NumberCell::Kind::Unreadable) status = Display::Displayed;
        }
    }
    if (status == Display::Dropped) ++report_.droppedRows;
    if (status == Display::Unknown && (has(kDropped) || has(kMsUntilDisplayed) || has(kMsBetweenDisplayChange)))
        ++report_.unknownDisplayStatusRows;

    if (firstOfPresent) {
        ++st.series.presents;
        if (status == Display::Dropped) ++st.series.droppedPresents;
        if (!std::isnan(times.seconds)) {
            if (st.lastSeconds && times.seconds < *st.lastSeconds) {
                ++st.series.timestampRegressions;
                ++report_.timestampRegressions;
            }
            st.lastSeconds = times.seconds;
        }
        if (times.qpc != kMissingQpc) {
            if (st.lastQpc && times.qpc < *st.lastQpc) {
                ++st.series.timestampRegressions;
                ++report_.timestampRegressions;
            }
            st.lastQpc = times.qpc;
        }
        if (has(kMsBetweenPresents)) pushDuration(row, kMsBetweenPresents, st.series.appPresent, times);
        if (has(kMsBetweenAppStart)) pushDuration(row, kMsBetweenAppStart, st.series.appFrame, times);
        if (has(kMsPcLatency)) pushDuration(row, kMsPcLatency, st.series.pcLatency, times);
    }
    if (status == Display::Displayed && has(kMsBetweenDisplayChange))
        pushDuration(row, kMsBetweenDisplayChange, st.series.displayed, times);
}

Result<ExternalFrameLog> Parser::finish() {
    if (!fatal_ && !started_) startNow();
    if (!fatal_) {
        reader_.finish(sink_);
        auto tail = reader_.takeTail();
        if (!fatal_ && !headerDone_ && tail.usable) {
            handleHeader(tail.cells);
        } else if (tail.present && headerDone_) {
            ++report_.truncatedTailRows;
        }
    }
    if (fatal_) return *fatal_;
    if (!headerDone_) {
        if (reader_.oversizedRecords() > 0)
            return makeError(ErrorCode::LimitExceeded, Subsystem::Analysis,
                             "The header row is larger than the supported maximum record size.");
        return makeError(ErrorCode::ParseError, Subsystem::Analysis, "The file is empty: there is no header row.", {}, false,
                         "Choose a PresentMon or FrameView per-frame log.");
    }

    ExternalFrameLog log;
    log.format = format_;
    log.metadata = metadata_;
    log.columns.appPresent = has(kMsBetweenPresents);
    log.columns.displayed = has(kMsBetweenDisplayChange);
    log.columns.appFrame = has(kMsBetweenAppStart);
    log.columns.pcLatency = has(kMsPcLatency);
    log.columns.timeSeconds = has(kTimeSeconds);
    log.columns.timeQpc = has(kTimeQpc);
    log.columns.presentId = has(kPresentId);
    log.columns.dropped = has(kDropped);

    report_.bytesRead = bytes_;
    report_.oversizedRecords = reader_.oversizedRecords();
    report_.streams = streams_.size();
    for (std::size_t c = 0; c < kColCount; ++c) {
        if (idx_[c] >= 0 && c != kProcessId && c != kSwapChain) report_.naCells[kSpecs[c].canonical] = naCounts_[c];
        if (invalidByColumn_[c] > 0) report_.invalidDurationsByColumn[kSpecs[c].canonical] = invalidByColumn_[c];
    }
    log.series.reserve(streams_.size());
    for (auto& [key, state] : streams_) {
        (void)key;
        log.series.push_back(std::move(state.series));
    }
    log.report = std::move(report_);
    return log;
}

}  // namespace

Result<ExternalFrameLog> parseExternalFrameLog(std::string_view bytes, const ParseLimits& limits,
                                               const ParseOptions& options) {
    Parser parser(limits, options);
    constexpr std::size_t kChunk = 1u << 16;
    for (std::size_t pos = 0; pos < bytes.size(); pos += kChunk) {
        if (!parser.feed(bytes.substr(pos, kChunk))) break;
    }
    return parser.finish();
}

Result<ExternalFrameLog> parseExternalFrameLog(std::istream& input, const ParseLimits& limits, const ParseOptions& options) {
    Parser parser(limits, options);
    std::string buffer(1u << 16, '\0');
    while (input.good()) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto got = static_cast<std::size_t>(input.gcount());
        if (got > 0 && !parser.feed(std::string_view(buffer.data(), got))) break;
    }
    if (input.bad()) return makeError(ErrorCode::IoError, Subsystem::Analysis, "The log could not be read.");
    return parser.finish();
}

}  // namespace ludoris::analysis::external
