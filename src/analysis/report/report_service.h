#pragma once
// B5.5: exports of session reports, comparisons and estimates as JSON (ludoris.report/1.0), CSV and self-contained HTML.
// Redaction is on unless the player opts into paths; measured data and estimates are kept in separate objects; files are
// created new (never overwritten) and never inside a game's folder.
#include "../../domain/result.h"
#include "../../domain/uuid.h"
#include "../../storage/redaction.h"
#include "../../storage/store.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace ludoris::analysis {

enum class ExportFormat { Json, Csv, Html };
Result<ExportFormat> parseExportFormat(const std::string& text);

struct ExportResult {
    std::vector<std::filesystem::path> files;
};

class ReportService {
public:
    ReportService(storage::Store& store, storage::RedactionContext redaction) : store_(store), redaction_(std::move(redaction)) {}

    // A further section of the next session report, redacted with the rest (the application's "how this game works").
    void attach(std::string key, nlohmann::json section) { attached_.emplace_back(std::move(key), std::move(section)); }

    // The redacted report document of one session.
    Result<nlohmann::json> sessionReport(const SessionId& session);
    // CSV writes the frames to `out` and the sensor series next to it as <name>.sensors.csv.
    Result<ExportResult> exportSession(const SessionId& session, ExportFormat format, const std::filesystem::path& out);
    // A document written as it is (a reference record, already redacted).
    Result<ExportResult> writeRecord(const nlohmann::json& record, const std::filesystem::path& out);
    // A comparison or estimate result document.
    Result<ExportResult> exportDocument(const nlohmann::json& document, const std::string& kind, ExportFormat format,
                                        const std::filesystem::path& out);

private:
    Status checkTarget(const std::filesystem::path& out);

    storage::Store& store_;
    storage::RedactionContext redaction_;
    std::vector<std::pair<std::string, nlohmann::json>> attached_;
};

}  // namespace ludoris::analysis
