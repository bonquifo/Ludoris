#pragma once
// B5.3: portable reference records, ludoris.reference/1.0. An export carries the measured summary figures, the test
// conditions and the hardware identity of one run, redacted. An import is validated strictly, stored as `imported` and
// unverified, and never presented as measured on this PC.
#include "../../domain/result.h"
#include "../../domain/uuid.h"
#include "../../storage/redaction.h"
#include "../../storage/store.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>

namespace ludoris::analysis {

inline constexpr const char* kReferenceSchema = "ludoris.reference/1.0";
inline constexpr const char* kReportSchema = "ludoris.report/1.0";

// The redacted reference record of a finished, analysed session.
Result<nlohmann::json> buildReference(storage::Store& store, const SessionId& session, const storage::RedactionContext& redaction);

struct ImportResult {
    SessionId session;
    GameId game;
    bool gameCreated = false;
};
void to_json(nlohmann::json& j, const ImportResult& r);

// Accepts a reference record, or a session report that embeds one. All or nothing. `game` forces the profile the record
// is attached to; otherwise a profile with the same build is used, and failing that one is created from the record.
Result<ImportResult> importReference(storage::Store& store, const std::filesystem::path& file,
                                     const std::optional<GameId>& game = std::nullopt);

}  // namespace ludoris::analysis
