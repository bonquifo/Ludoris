#include "report_service.h"

#include "../../platform/text.h"
#include "../../storage/interchange.h"
#include "../../storage/repositories.h"
#include "../analysis_version.h"
#include "../compare/comparison_service.h"
#include "../rules/rules_config.h"
#include "../services/diagnostic_service.h"
#include "../services/session_service.h"
#include "html.h"
#include "reference.h"

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <system_error>

namespace ludoris::analysis {

namespace {

using storage::CsvCell;
using storage::CsvWriter;

constexpr std::int64_t kChartBuckets = 480;
constexpr std::size_t kMaxSensorCharts = 6;

Status writeNewFile(const std::filesystem::path& out, const std::string& content) {
    std::filesystem::path partial = out;
    partial += L".partial";
    {
        std::ofstream f(partial, std::ios::binary | std::ios::trunc);
        if (!f) return makeError(ErrorCode::IoError, Subsystem::Storage, "The export file could not be created.");
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        f.flush();
        if (!f) {
            std::error_code ec;
            std::filesystem::remove(partial, ec);
            return makeError(ErrorCode::DiskFull, Subsystem::Storage, "The export could not be written completely.");
        }
    }
    std::error_code ec;
    std::filesystem::rename(partial, out, ec);
    if (ec) {
        std::filesystem::remove(partial, ec);
        return makeError(ErrorCode::IoError, Subsystem::Storage, "The export file could not be finished.");
    }
    return Ok();
}

std::vector<CsvCell> cells(std::initializer_list<CsvCell> list) { return std::vector<CsvCell>(list); }

CsvCell optionalCell(const nlohmann::json& v) {
    if (v.is_number_integer()) return v.get<std::int64_t>();
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) return v.get<std::string>();
    return std::monostate{};
}

// Flattens a document into path,value rows.
void flatten(const nlohmann::json& v, const std::string& path, CsvWriter& csv, int depth) {
    if (v.is_object() && depth < 12) {
        for (const auto& [k, x] : v.items()) flatten(x, path.empty() ? k : path + "." + k, csv, depth + 1);
    } else if (v.is_array() && depth < 12) {
        for (std::size_t i = 0; i < v.size(); ++i) flatten(v[i], path + "[" + std::to_string(i) + "]", csv, depth + 1);
    } else {
        csv.writeRow({path, v.is_boolean() ? CsvCell(std::string(v.get<bool>() ? "true" : "false")) : optionalCell(v)});
    }
}

}  // namespace

Result<ExportFormat> parseExportFormat(const std::string& text) {
    if (text == "json") return ExportFormat::Json;
    if (text == "csv") return ExportFormat::Csv;
    if (text == "html") return ExportFormat::Html;
    return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The export format must be json, csv or html.", text);
}

Status ReportService::checkTarget(const std::filesystem::path& out) {
    std::error_code ec;
    const auto absolute = std::filesystem::weakly_canonical(out, ec);
    if (ec || absolute.filename().empty()) return makeError(ErrorCode::InvalidArgument, Subsystem::Storage, "The export path is not usable.");
    if (std::filesystem::exists(absolute, ec))
        return makeError(ErrorCode::AlreadyExists, Subsystem::Storage, "That file already exists; choose a new name.");
    if (!std::filesystem::is_directory(absolute.parent_path(), ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "The export folder does not exist.");
    const auto lower = [](std::wstring s) {
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return s;
    };
    const std::wstring target = lower(absolute.parent_path().wstring()) + L"\\";
    auto g = store_.lock();
    LUDORIS_TRY(games, storage::games::all(g.db()));
    for (const auto& game : games.value()) {
        if (!game.profile.selectedPath) continue;
        const auto folder = lower(std::filesystem::path(fromUtf8(*game.profile.selectedPath)).parent_path().wstring()) + L"\\";
        if (target.rfind(folder, 0) == 0)
            return makeError(ErrorCode::PathUnsafe, Subsystem::Storage, "Ludoris never writes into a game's folder; choose another location.");
    }
    return Ok();
}

Result<nlohmann::json> ReportService::sessionReport(const SessionId& session) {
    LUDORIS_TRY(reference, buildReference(store_, session, redaction_));
    DiagnosticService diagnostics(store_);
    LUDORIS_TRY(findings, diagnostics.findings(session));
    LUDORIS_TRY(evidence, diagnostics.evidence(session));

    nlohmann::json recording;
    nlohmann::json estimates = nlohmann::json::array();
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, storage::sessions::get(g.db(), session));
        const auto& s = row.value();
        const auto optional = [](const std::optional<std::int64_t>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); };
        recording = {{"id", s.id},
                     {"origin", s.origin},
                     {"kind", s.kind},
                     {"completeness", s.completeness},
                     {"stopReason", s.stopReason},
                     {"startUtc", s.startUtc ? nlohmann::json(s.startUtc->value) : nlohmann::json(nullptr)},
                     {"activeDurationNs", optional(s.activeDurationNs)},
                     {"framesReceived", optional(s.framesReceived)},
                     {"framesLost", optional(s.framesLost)},
                     {"providerVersions", s.providerVersions}};
        LUDORIS_TRY(st, g.db().prepare("SELECT DISTINCT e.estimate_json FROM estimates e JOIN estimate_sources s ON s.estimate_id = e.id "
                                       "WHERE s.session_id = ? ORDER BY e.created_utc, e.id;"));
        st.value().bind(1, session.toString());
        for (;;) {
            LUDORIS_TRY(step, st.value().step());
            if (!step.value()) break;
            const auto e = nlohmann::json::parse(st.value().text(0), nullptr, false);
            if (e.is_discarded()) continue;
            estimates.push_back({{"id", e.value("id", "")}, {"status", e.value("status", "")}, {"method", e.value("method", "")},
                                 {"avgFps", e.value("avgFps", nlohmann::json())}, {"caveats", e.value("caveats", nlohmann::json())}});
        }
    }
    nlohmann::json report = {
        {"schema", kReportSchema},
        {"kind", "session"},
        {"versions", {{"metrics", kMetricsVersion}, {"hitch", kHitchVersion}, {"rules", kRulesVersion}}},
        {"percentileConvention", kPercentileConvention},
        {"session", recording},
        {"findings", findings.value()},
        {"evidence", evidence.value()},
        {"estimates", estimates},
    };
    for (const auto& [key, section] : attached_) report[key] = section;
    report = storage::redactJson(report, redaction_);
    report["reference"] = reference.value();   // already redacted
    return report;
}

Result<ExportResult> ReportService::exportSession(const SessionId& session, ExportFormat format, const std::filesystem::path& out) {
    LUDORIS_CHECK(checkTarget(out));
    ExportResult result;
    if (format == ExportFormat::Json) {
        LUDORIS_TRY(report, sessionReport(session));
        LUDORIS_CHECK(writeNewFile(out, report.value().dump(2) + "\n"));
        result.files.push_back(out);
        return result;
    }
    if (format == ExportFormat::Html) {
        LUDORIS_TRY(report, sessionReport(session));
        TimelineRequest request;
        request.buckets = kChartBuckets;
        LUDORIS_TRY(timeline, SessionService(store_).timeline(session, request));
        std::vector<Chart> charts;
        // The first domain only; the others are in the CSV and JSON exports.
        if (const auto& frameDomains = timeline.value()["frames"]; !frameDomains.empty()) {
            const auto first = frameDomains.items().begin();
            Chart c{"Frame time, " + first.key(), "ms", {}};
            for (const auto& b : first.value()["buckets"]) {
                ChartPoint p;
                p.seconds = b.value("startNs", 0.0) / 1e9;
                if (b.contains("max") && b["max"].is_number()) p.high = b["max"].get<double>();
                if (b.contains("min") && b["min"].is_number()) p.low = b["min"].get<double>();
                c.points.push_back(p);
            }
            charts.push_back(std::move(c));
        }
        std::size_t sensorCharts = 0;
        for (const auto& s : timeline.value()["sensors"]) {
            const std::string metric = s.value("metric", "");
            const bool shown = metric.find("utilization_percent") != std::string::npos || metric.find("temperature_c") != std::string::npos ||
                               metric.find("power_w") != std::string::npos || metric == "cpu.process.percent_of_system" ||
                               metric == "memory.process.working_set_bytes";
            if (!shown || s.value("status", "") != "ok" || sensorCharts >= kMaxSensorCharts) continue;
            Chart c{metric, s.value("unit", ""), {}};
            for (const auto& point : s["points"]) {
                ChartPoint p;
                p.seconds = point.value("startNs", 0.0) / 1e9;
                if (point["value"].is_number()) p.low = p.high = point["value"].get<double>();
                c.points.push_back(p);
            }
            charts.push_back(std::move(c));
            ++sensorCharts;
        }
        LUDORIS_CHECK(writeNewFile(out, renderSessionHtml(report.value(), charts)));
        result.files.push_back(out);
        return result;
    }

    std::filesystem::path sensorsOut = out;
    sensorsOut.replace_extension();
    sensorsOut += L".sensors.csv";
    LUDORIS_CHECK(checkTarget(sensorsOut));
    std::ostringstream frames, sensors;
    {
        auto g = store_.lock();
        LUDORIS_TRY(row, storage::sessions::get(g.db(), session));
        (void)row;
        CsvWriter f(frames);
        f.writeRow(cells({std::string("domain"), std::string("stream"), std::string("seq"), std::string("elapsed_ns"),
                          std::string("duration_ms"), std::string("frame_type"), std::string("display_result"),
                          std::string("cpu_busy_ms"), std::string("cpu_wait_ms"), std::string("gpu_busy_ms"), std::string("gpu_wait_ms")}));
        LUDORIS_TRY(st, g.db().prepare("SELECT s.domain, s.swapchain_key, f.seq, f.elapsed_ns, f.duration_ms, f.frame_type, f.display_result, "
                                       "f.cpu_busy_ms, f.cpu_wait_ms, f.gpu_busy_ms, f.gpu_wait_ms FROM frame_intervals f "
                                       "JOIN session_streams s ON s.sid = f.stream_sid WHERE s.session_id = ? ORDER BY s.domain, s.sid, f.seq;"));
        st.value().bind(1, session.toString());
        for (;;) {
            LUDORIS_TRY(step, st.value().step());
            if (!step.value()) break;
            const auto real = [&](int i) { const auto v = st.value().optF64(i); return v ? CsvCell(*v) : CsvCell(std::monostate{}); };
            f.writeRow({st.value().text(0), st.value().text(1), st.value().i64(2), st.value().i64(3), real(4), st.value().text(5),
                        st.value().text(6), real(7), real(8), real(9), real(10)});
        }
        CsvWriter s(sensors);
        s.writeRow(cells({std::string("metric"), std::string("entity"), std::string("scope"), std::string("unit"), std::string("source"),
                          std::string("start_ns"), std::string("end_ns"), std::string("value"), std::string("status")}));
        LUDORIS_TRY(q, g.db().prepare("SELECT c.metric, c.entity_id, c.scope, c.unit, c.source, x.start_ns, x.end_ns, x.value, x.status "
                                      "FROM sensor_samples x JOIN sensor_channels c ON c.session_sid = x.session_sid AND c.channel_id = x.channel_id "
                                      "WHERE x.session_sid = (SELECT sid FROM sessions WHERE id = ?) ORDER BY x.channel_id, x.seq;"));
        q.value().bind(1, session.toString());
        for (;;) {
            LUDORIS_TRY(step, q.value().step());
            if (!step.value()) break;
            const auto value = q.value().optF64(7);
            s.writeRow({q.value().text(0), storage::redactText(q.value().text(1), redaction_), q.value().text(2), q.value().text(3),
                        q.value().text(4), q.value().i64(5), q.value().i64(6), value ? CsvCell(*value) : CsvCell(std::monostate{}),
                        q.value().text(8)});
        }
    }
    LUDORIS_CHECK(writeNewFile(out, frames.str()));
    result.files.push_back(out);
    LUDORIS_CHECK(writeNewFile(sensorsOut, sensors.str()));
    result.files.push_back(sensorsOut);
    return result;
}

Result<ExportResult> ReportService::writeRecord(const nlohmann::json& record, const std::filesystem::path& out) {
    LUDORIS_CHECK(checkTarget(out));
    LUDORIS_CHECK(writeNewFile(out, record.dump(2) + "\n"));
    ExportResult result;
    result.files.push_back(out);
    return result;
}

Result<ExportResult> ReportService::exportDocument(const nlohmann::json& document, const std::string& kind, ExportFormat format,
                                                   const std::filesystem::path& out) {
    LUDORIS_CHECK(checkTarget(out));
    const nlohmann::json redacted = storage::redactJson(document, redaction_);
    std::string content;
    if (format == ExportFormat::Json) {
        const nlohmann::json wrapper = {{"schema", kReportSchema}, {"kind", kind}, {kind, redacted}};
        content = wrapper.dump(2) + "\n";
    } else if (format == ExportFormat::Html) {
        content = renderDocumentHtml("Ludoris " + kind, redacted);
    } else {
        std::ostringstream text;
        CsvWriter csv(text);
        csv.writeRow({std::string("field"), std::string("value")});
        flatten(redacted, "", csv, 0);
        content = text.str();
    }
    LUDORIS_CHECK(writeNewFile(out, content));
    ExportResult result;
    result.files.push_back(out);
    return result;
}

}  // namespace ludoris::analysis
