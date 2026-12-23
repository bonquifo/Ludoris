#include "reference.h"

#include "../../platform/qpc.h"
#include "../../platform/sha256.h"
#include "../../platform/uuid_gen.h"
#include "../../storage/interchange.h"
#include "../../storage/repositories.h"
#include "../analysis_version.h"
#include "../compare/comparison_service.h"

#include <algorithm>

namespace ludoris::analysis {

namespace {

using storage::Connection;
using storage::FieldReader;

constexpr std::int64_t kMaxUtcMicros = 4'102'444'800'000'000LL;   // 2100-01-01

Error invalid(const std::string& why) {
    return makeError(ErrorCode::ValidationFailed, Subsystem::Analysis, "The import data is invalid: " + why + ".", why);
}

bool isHex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

struct ImportedRun {
    nlohmann::json reference;
    SessionId session;
    std::string gameName;
    std::optional<std::string> fingerprint;
    std::int64_t startUtc = 0;
    double activeSeconds = 0;
    SessionKind kind = SessionKind::Baseline;
    std::string completeness;
    TestConditions conditions;
    FieldMap fields;
    nlohmann::json labels = nlohmann::json::object();
    std::map<FrameDomain, nlohmann::json> summaries;   // the stored metrics_json per domain
    std::map<FrameDomain, std::int64_t> eligible;
};

Result<ImportedRun> validate(const nlohmann::json& doc) {
    ImportedRun out;
    out.reference = doc;
    const FieldReader root(doc, "reference");
    LUDORIS_TRY(id, root.uuid("sourceSessionId"));
    const auto parsedId = SessionId::parse(id.value());
    if (!parsedId) return invalid("sourceSessionId");
    out.session = *parsedId;

    LUDORIS_TRY(game, root.object("game"));
    const FieldReader g(*game.value(), "reference.game");
    LUDORIS_TRY(name, g.str("name", 256));
    out.gameName = name.value();
    LUDORIS_TRY(fingerprint, g.optStr("buildFingerprint", 64));
    out.fingerprint = fingerprint.value();
    if (out.fingerprint && !isHex64(*out.fingerprint)) return invalid("game.buildFingerprint is not a fingerprint");

    LUDORIS_TRY(measured, root.object("measured"));
    const FieldReader m(*measured.value(), "reference.measured");
    LUDORIS_TRY(start, m.integer("startUtc", 0, kMaxUtcMicros));
    out.startUtc = start.value();
    LUDORIS_TRY(active, m.number("activeSeconds", 0.0, 7.0 * 86400.0));
    out.activeSeconds = active.value();
    LUDORIS_TRY(kind, m.enumValue<SessionKind>("kind"));
    out.kind = kind.value();
    LUDORIS_TRY(completeness, m.str("completeness", 16));
    out.completeness = completeness.value();
    if (out.completeness != "complete" && out.completeness != "partial" && out.completeness != "limited" && out.completeness != "unknown")
        return invalid("measured.completeness");

    LUDORIS_TRY(conditions, root.object("conditions"));
    try {
        from_json(*conditions.value(), out.conditions);
    } catch (const std::exception&) {
        return invalid("conditions cannot be read");
    }
    if (!conditionsIssues(out.conditions).empty()) return invalid("conditions: " + conditionsIssues(out.conditions).front());

    LUDORIS_TRY(fields, root.object("fields"));
    for (const auto& [key, value] : fields.value()->items()) {
        if (std::find(allFields().begin(), allFields().end(), key) == allFields().end()) return invalid("fields has an unknown name");
        if (!value.is_string() || value.get<std::string>().empty() || value.get<std::string>().size() > 256)
            return invalid("fields." + key + " must be short text");
        // Condition fields are always derived from the conditions themselves; only the rest is taken from the record.
        if (fieldKind(key) != FieldKind::Condition || key == field::kBuild || key == field::kCollector)
            out.fields[key] = value.get<std::string>();
    }
    addConditionFields(out.fields, out.conditions);
    if (out.fingerprint) out.fields[field::kBuild] = *out.fingerprint;
    else out.fields.erase(field::kBuild);

    if (const auto it = doc.find("labels"); it != doc.end() && it->is_object()) {
        for (const char* key : {"gpu_name", "cpu_name"})
            if (it->contains(key)) {
                const auto& v = (*it)[key];
                if (!v.is_string() || v.get<std::string>().size() > 256) return invalid("labels must be short text");
                out.labels[key] = v;
            }
    }

    LUDORIS_TRY(algorithm, root.object("algorithm"));
    const FieldReader a(*algorithm.value(), "reference.algorithm");
    LUDORIS_TRY(version, a.str("metrics", 32));
    LUDORIS_TRY(convention, a.str("percentileConvention", 64));
    if (version.value() != kMetricsVersion || convention.value() != kPercentileConvention)
        return makeError(ErrorCode::UnsupportedFormat, Subsystem::Analysis,
                         "The record was computed with a different metrics version, so it cannot be compared.", version.value());

    LUDORIS_TRY(metrics, root.object("metrics"));
    if (metrics.value()->empty()) return invalid("metrics is empty");
    for (const auto& [domainName, block] : metrics.value()->items()) {
        const auto domain = parseEnum<FrameDomain>(domainName);
        if (!domain || !block.is_object()) return invalid("metrics has an unknown domain");
        const FieldReader r(block, "reference.metrics." + domainName);
        LUDORIS_TRY(frames, r.integer("eligibleFrames", 0, 1'000'000'000));
        LUDORIS_TRY(avg, r.optNumber("avgFps", 0.01, 100000.0));
        LUDORIS_TRY(low, r.optNumber("onePercentLowFps", 0.01, 100000.0));
        LUDORIS_TRY(p50, r.optNumber("p50Ms", 0.0, 1e7));
        LUDORIS_TRY(p95, r.optNumber("p95Ms", 0.0, 1e7));
        LUDORIS_TRY(p99, r.optNumber("p99Ms", 0.0, 1e7));
        LUDORIS_TRY(p999, r.optNumber("p999Ms", 0.0, 1e7));
        LUDORIS_TRY(hitches, r.optNumber("hitchCount", 0.0, 1e7));
        LUDORIS_TRY(excess, r.optNumber("hitchExcessMs", 0.0, 1e9));
        LUDORIS_TRY(coverage, r.optNumber("coverage", 0.0, 1.0));
        LUDORIS_TRY(seconds, r.optNumber("activeSeconds", 0.0, 7.0 * 86400.0));
        double previous = 0.0;
        for (const auto& p : {p50.value(), p95.value(), p99.value(), p999.value()}) {
            if (!p) continue;
            if (*p + 1e-9 < previous) return invalid("the frame-time percentiles are out of order");
            previous = *p;
        }
        if (frames.value() == 0 && avg.value()) return invalid("a frame rate without any frame");
        const auto v = [](const std::optional<double>& x) { return x ? nlohmann::json(*x) : nlohmann::json(nullptr); };
        out.eligible[*domain] = frames.value();
        out.summaries[*domain] = {
            {"avgFps", v(avg.value())},
            {"onePercentLowFps", v(low.value())},
            {"full", {{"p50_ms", v(p50.value())}, {"p95_ms", v(p95.value())}, {"p99_ms", v(p99.value())}, {"p999_ms", v(p999.value())},
                      {"coverage", v(coverage.value())}, {"active_seconds", v(seconds.value())}, {"counts", {{"eligible", frames.value()}}}}},
            {"hitchSummary", {{"count", v(hitches.value())}, {"excessMs", v(excess.value())}}}};
    }
    return out;
}

// The local profile an imported run belongs to: one whose inspected build has the same fingerprint.
Result<std::optional<std::pair<GameId, BuildId>>> gameWithBuild(Connection& db, const std::string& fingerprint) {
    LUDORIS_TRY(games, storage::games::all(db));
    for (const auto& g : games.value()) {
        LUDORIS_TRY(builds, storage::builds::forGame(db, g.profile.id));
        for (const auto& b : builds.value())
            if (buildFingerprint(b.sha256) == fingerprint) return std::optional(std::make_pair(g.profile.id, b.id));
    }
    return std::optional<std::pair<GameId, BuildId>>{};
}

}  // namespace

void to_json(nlohmann::json& j, const ImportResult& r) {
    j = {{"sessionId", r.session}, {"gameId", r.game}, {"gameCreated", r.gameCreated}, {"origin", "imported"}, {"authenticity", "unverified"}};
}

Result<nlohmann::json> buildReference(storage::Store& store, const SessionId& session, const storage::RedactionContext& redaction) {
    LUDORIS_CHECK(ensureAnalyzed(store, session));
    auto g = store.lock();
    LUDORIS_TRY(run, loadRunDescriptor(g.db(), session));
    LUDORIS_TRY(row, storage::sessions::get(g.db(), session));
    LUDORIS_TRY(game, storage::games::get(g.db(), row.value().gameId));
    const auto& d = run.value();

    TestConditions conditions;
    if (!row.value().conditions.empty()) {
        try {
            from_json(row.value().conditions, conditions);
        } catch (const std::exception& e) {
            return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The stored test conditions cannot be read.", e.what());
        }
    }
    const auto fingerprint = d.fields.count(field::kBuild) ? nlohmann::json(d.fields.at(field::kBuild)) : nlohmann::json(nullptr);
    nlohmann::json metrics = nlohmann::json::object();
    for (const auto& [domain, m] : d.metrics) metrics[std::string(toString(domain))] = m;
    const double seconds = d.metrics.begin()->second.activeSeconds.value_or(0.0);
    nlohmann::json out = {
        {"schema", kReferenceSchema},
        {"exportedUtc", utcNowMicros()},
        {"sourceSessionId", session},
        {"game", {{"name", game.value().profile.displayName}, {"buildFingerprint", fingerprint}}},
        {"measured",
         {{"startUtc", d.startUtc}, {"activeSeconds", seconds}, {"kind", row.value().kind}, {"completeness", d.completeness},
          {"origin", d.imported ? "imported" : "local"}}},
        {"conditions", conditions},
        {"fields", d.fields},
        {"labels", d.labels},
        {"algorithm", {{"metrics", kMetricsVersion}, {"percentileConvention", kPercentileConvention}}},
        {"metrics", metrics},
    };
    return storage::redactJson(out, redaction);
}

Result<ImportResult> importReference(storage::Store& store, const std::filesystem::path& file, const std::optional<GameId>& forced) {
    storage::ImportLimits limits;
    limits.allowedSchemas = {kReferenceSchema, kReportSchema};
    LUDORIS_TRY(text, storage::readBoundedFile(file, limits));
    LUDORIS_TRY(doc, storage::parseBoundedJson(text.value(), limits));
    LUDORIS_CHECK(storage::requireAllowedSchema(doc.value(), limits));
    nlohmann::json reference = doc.value();
    if (reference["schema"] == kReportSchema) {
        if (!reference.contains("reference") || !reference["reference"].is_object() ||
            reference["reference"].value("schema", "") != kReferenceSchema)
            return invalid("this report holds no reference record");
        reference = reference["reference"];
    }
    LUDORIS_TRY(parsed, validate(reference));
    const ImportedRun& run = parsed.value();
    LUDORIS_TRY(digest, sha256Hex(run.reference.dump()));

    auto g = store.lock();
    Connection& db = g.db();
    {
        LUDORIS_TRY(st, db.prepare("SELECT (SELECT COUNT(*) FROM import_provenance WHERE original_sha256 = ?1) + "
                                   "(SELECT COUNT(*) FROM sessions WHERE id = ?2);"));
        st.value().bind(1, digest.value()).bind(2, run.session.toString());
        LUDORIS_TRY(step, st.value().step());
        if (step.value() && st.value().i64(0) > 0)
            return makeError(ErrorCode::AlreadyExists, Subsystem::Analysis,
                             "This run is already in your library (imported before, or recorded here).");
    }

    LUDORIS_TRY(tx, storage::Transaction::begin(db));
    const UtcMicros now{utcNowMicros()};
    ImportResult result;
    result.session = run.session;
    std::optional<BuildId> build;
    if (forced) {
        LUDORIS_TRY(existing, storage::games::get(db, *forced));
        result.game = existing.value().profile.id;
    }
    if (run.fingerprint) {
        LUDORIS_TRY(match, gameWithBuild(db, *run.fingerprint));
        if (match.value() && (!forced || match.value()->first == *forced)) {
            result.game = match.value()->first;
            build = match.value()->second;
        }
    }
    if (result.game.isNil()) {
        // Records of the same imported game share one profile.
        LUDORIS_TRY(identity, sha256Hex("ludoris.imported:" + run.fingerprint.value_or("name:" + run.gameName)));
        LUDORIS_TRY(known, storage::games::findByIdentity(db, identity.value()));
        if (known.value()) {
            result.game = known.value()->profile.id;
        } else {
            storage::GameRow game;
            game.profile.id = newId<GameTag>();
            game.profile.displayName = run.gameName;
            game.profile.availability = Availability::PathNotSaved;
            game.profile.createdUtc = game.profile.updatedUtc = now;
            game.pathIdentity = identity.value();
            LUDORIS_CHECK(storage::games::insert(db, game));
            result.game = game.profile.id;
            result.gameCreated = true;
        }
    }

    storage::SessionRow row;
    row.id = run.session;
    row.gameId = result.game;
    row.buildId = build;
    row.origin = SessionOrigin::Imported;
    row.kind = run.kind;
    row.state = CaptureState::Completed;
    if (run.startUtc > 0) row.startUtc = UtcMicros{run.startUtc};
    row.conditions = run.conditions;
    row.captureProfile = {{"imported", true}, {"fields", run.fields}, {"labels", run.labels}};
    row.activeDurationNs = static_cast<std::int64_t>(run.activeSeconds * 1e9);
    row.completeness = run.completeness;
    row.createdUtc = row.updatedUtc = now;
    LUDORIS_CHECK(storage::sessions::insert(db, row));

    for (const auto& [domain, metrics] : run.summaries) {
        const nlohmann::json coverage = {{"coverage", metrics["full"]["coverage"]}, {"inconsistent", false}};
        LUDORIS_TRY(st, db.prepare("INSERT INTO summaries(id, session_id, stream_id, domain, selector, algorithm_version, eligible_count, "
                                   "excluded_count, coverage_json, metrics_json, created_utc) VALUES(?,?,NULL,?,?,?,?,0,?,?,?);"));
        st.value().bind(1, newUuid().toString()).bind(2, row.id.toString()).bind(3, std::string(toString(domain)))
            .bind(4, std::string(storage::kWholeSessionSelector)).bind(5, std::string(kMetricsVersion)).bind(6, run.eligible.at(domain))
            .bind(7, coverage.dump()).bind(8, metrics.dump()).bind(9, now.value);
        LUDORIS_CHECK(st.value().run());
    }
    LUDORIS_TRY(st, db.prepare("INSERT INTO import_provenance(id, session_id, format, format_version, original_sha256, authenticity, imported_utc) "
                               "VALUES(?,?,?,?,?,'unverified',?);"));
    st.value().bind(1, newUuid().toString()).bind(2, row.id.toString()).bind(3, std::string("ludoris.reference")).bind(4, std::string("1.0"))
        .bind(5, digest.value()).bind(6, now.value);
    LUDORIS_CHECK(st.value().run());
    LUDORIS_CHECK(tx.value().commit());
    return result;
}

}  // namespace ludoris::analysis
