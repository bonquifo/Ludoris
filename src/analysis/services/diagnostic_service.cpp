#include "diagnostic_service.h"


#include "../../platform/sha256.h"
#include "../../storage/repositories.h"
#include "../analysis_version.h"
#include "../metrics/frame_metrics.h"
#include "../metrics/hitch_detector.h"
#include "../observations.h"
#include "../sensors/sensor_series.h"
#include "../windows/window_features.h"

#include <algorithm>
#include <array>
#include <chrono>

namespace ludoris::analysis {

namespace {

// What a detailed trace observed inside the game; everything stays absent for other recordings.
void fillDetail(SessionContext& context, const Observations& o) {
    for (const auto& m : o.modules)
        if (m.role == "overlay" || m.role == "capture_tool") context.overlayModules.push_back(m.name);
    // A partial list still shows what was found, but not that there was nothing to find.
    context.modulesSeen = o.moduleStatus == "ok" || !context.overlayModules.empty();
    if (o.cpuSamples && !context.overlayModules.empty()) {
        double share = 0.0;
        for (const auto& r : o.cpuSamples->roles)
            if (r.role == "overlay" || r.role == "capture_tool") share += r.share;
        context.overlayCpuShare = share;
    }
    if (o.gpuPaging && o.gpuPaging->status == "ok") context.pagedBytesTotal = o.gpuPaging->bytes;
    if (o.allocations)
        context.allocationsPerSecond = o.allocations->reservePerSecond + o.allocations->commitPerSecond + o.allocations->releasePerSecond;
    if (!o.wakePairs.empty()) {
        const auto& w = o.wakePairs.front();
        context.topWakePair = w.from + " -> " + w.to + " (" + std::to_string(static_cast<int>(w.share * 100.0 + 0.5)) + "% of wake-ups)";
    }
    if (!o.fileCategories.empty()) {
        double all = 0.0, game = 0.0, cache = 0.0;
        for (const auto& c : o.fileCategories) {
            all += c.readBytes;
            if (c.category == "game") game = c.readBytes;
            if (c.category == "shader_cache") cache = c.writeBytes;
        }
        if (all > 0) context.gameDataReadShare = game / all;
        context.gameCacheWriteBytes = cache;
    }
}

using storage::Connection;

constexpr const char* kAnalysisSchema = "ludoris.analysis/1.0";
constexpr const char* kEvidenceMethodPrefix = "ludoris.analysis:";

// A stable id for a derived row: the same session, rule and position always give the same id.
Result<std::string> derivedId(const std::string& key) {
    LUDORIS_TRY(hex, sha256Hex(key));
    std::array<std::uint8_t, 16> b{};
    for (std::size_t i = 0; i < b.size(); ++i) b[i] = static_cast<std::uint8_t>(std::stoul(hex.value().substr(2 * i, 2), nullptr, 16));
    return Uuid::fromRandomBytes(b).toString();
}

struct StreamInfo {
    std::int64_t sid = 0;
    std::string id;
    FrameDomain domain = FrameDomain::AppFrame;
    nlohmann::json attribution = nlohmann::json::object();
    std::int64_t frames = 0;
};

// The busiest stream of each domain (ties: the lowest sid).
Result<std::vector<StreamInfo>> busiestStreams(Connection& db, const SessionId& session) {
    LUDORIS_TRY(st, db.prepare("SELECT s.sid, s.id, s.domain, s.attribution_json, "
                               "(SELECT COUNT(*) FROM frame_intervals f WHERE f.session_sid = (SELECT sid FROM sessions WHERE id = s.session_id) "
                               "AND f.stream_sid = s.sid) AS n FROM session_streams s WHERE s.session_id = ? ORDER BY s.domain, n DESC, s.sid;"));
    st.value().bind(1, session.toString());
    std::vector<StreamInfo> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        const auto domain = parseEnum<FrameDomain>(st.value().text(2));
        if (!domain) return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored stream has an unknown frame domain.");
        if (std::any_of(out.begin(), out.end(), [&](const StreamInfo& s) { return s.domain == *domain; })) continue;
        StreamInfo s;
        s.sid = st.value().i64(0);
        s.id = st.value().text(1);
        s.domain = *domain;
        s.attribution = nlohmann::json::parse(st.value().text(3), nullptr, false);
        s.frames = st.value().i64(4);
        out.push_back(std::move(s));
    }
    return out;
}

Result<std::map<std::int64_t, FrameBusy>> loadBusy(Connection& db, const SessionId& session, std::int64_t streamSid) {
    LUDORIS_TRY(st, db.prepare("SELECT seq, cpu_busy_ms, gpu_busy_ms FROM frame_intervals WHERE session_sid = "
                               "(SELECT sid FROM sessions WHERE id = ?) AND stream_sid = ?;"));
    st.value().bind(1, session.toString()).bind(2, streamSid);
    std::map<std::int64_t, FrameBusy> out;
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out[st.value().i64(0)] = FrameBusy{st.value().optF64(1), st.value().optF64(2)};
    }
    return out;
}

// Static facts of the same build, reported next to the run (never used to decide a bottleneck).
Result<nlohmann::json> staticCorroboration(Connection& db, const std::optional<BuildId>& build) {
    nlohmann::json out = nlohmann::json::array();
    if (!build) return out;
    LUDORIS_TRY(st, db.prepare("SELECT e.subsystem, e.conclusion, e.strength FROM inspection_evidence e JOIN inspections i ON i.id = e.inspection_id "
                               "WHERE i.build_id = ? AND e.status = 'ok' AND lower(e.subsystem) LIKE '%graphic%' "
                               "ORDER BY e.subsystem, e.conclusion, e.strength LIMIT 20;"));
    st.value().bind(1, build->toString());
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back({{"subsystem", st.value().text(0)}, {"conclusion", st.value().text(1)}, {"strength", st.value().text(2)},
                       {"note", "static fact about this build; not evidence that it ran"}});
    }
    return out;
}

nlohmann::json measuredValue(const Measured<double>& m) { return m.hasValue() ? nlohmann::json(*m.value) : nlohmann::json(nullptr); }

Status deleteExisting(Connection& db, const SessionId& session) {
    {
        LUDORIS_TRY(st, db.prepare("DELETE FROM findings WHERE session_id = ?;"));
        st.value().bind(1, session.toString());
        LUDORIS_CHECK(st.value().run());
    }
    {
        LUDORIS_TRY(st, db.prepare("DELETE FROM evidence WHERE session_id = ? AND method LIKE ?;"));
        st.value().bind(1, session.toString()).bind(2, std::string(kEvidenceMethodPrefix) + "%");
        LUDORIS_CHECK(st.value().run());
    }
    LUDORIS_TRY(st, db.prepare("DELETE FROM summaries WHERE session_id = ?;"));
    st.value().bind(1, session.toString());
    return st.value().run();
}

std::int64_t nowUtcMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

struct Computed {
    nlohmann::json document;
    std::vector<RuleOutcome> outcomes;
    struct Summary {
        StreamInfo stream;
        std::int64_t eligible = 0, excluded = 0;
        nlohmann::json coverage, metrics;
    };
    std::vector<Summary> summaries;
    PerformanceModel model;
};

Result<Computed> compute(Connection& db, const SessionId& id, const RulesConfig& config) {
    LUDORIS_TRY(session, storage::sessions::get(db, id));
    const auto& s = session.value();
    if (s.origin == SessionOrigin::Imported)
        return makeError(ErrorCode::InvalidState, Subsystem::Analysis,
                         "An imported record holds only summary figures, so it cannot be analysed again.");
    if (s.state != CaptureState::Completed) {
        return makeError(ErrorCode::InvalidState, Subsystem::Analysis,
                         "Only a finished session can be analysed (run `sessions recover` for an interrupted one).",
                         "state is " + std::string(toString(s.state)));
    }
    TestConditions conditions;
    if (!s.conditions.empty()) {
        try {
            from_json(s.conditions, conditions);
        } catch (const std::exception& e) {
            return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "The stored test conditions cannot be read.", e.what());
        }
    }
    std::optional<SelectionWindow> selection;
    if (conditions.selectedSegment) {
        selection = SelectionWindow{static_cast<std::int64_t>(conditions.selectedSegment->startSeconds * 1e9),
                                    static_cast<std::int64_t>(conditions.selectedSegment->endSeconds * 1e9)};
    } else if (conditions.warmupSeconds > 0) {
        selection = SelectionWindow{static_cast<std::int64_t>(conditions.warmupSeconds * 1e9), kOpenEndNs};
    }

    LUDORIS_TRY(streams, busiestStreams(db, id));
    LUDORIS_TRY(channels, loadSensorChannels(db, id));

    Computed out;
    nlohmann::json metricsByDomain = nlohmann::json::object();
    nlohmann::json hitchesByDomain = nlohmann::json::object();
    std::optional<std::size_t> primary;
    std::vector<FrameSeries> series;
    std::vector<HitchReport> hitchReports;
    for (const auto& stream : streams.value()) {
        LUDORIS_TRY(fs, loadFrameSeries(db, id, stream.sid, stream.domain));
        MetricsOptions options;
        options.targetFps = conditions.targetFps;
        options.window = selection;
        LUDORIS_TRY(metrics, computeFrameMetrics(fs.value(), options));
        HitchConfig hitchConfig;
        hitchConfig.targetFps = conditions.targetFps;
        hitchConfig.window = selection;
        LUDORIS_TRY(hitches, detectHitches(fs.value(), hitchConfig));
        const auto& m = metrics.value();
        nlohmann::json full = m;
        nlohmann::json hitchJson = hitches.value();
        const std::string domain(toString(stream.domain));
        metricsByDomain[domain] = full;
        hitchesByDomain[domain] = hitchJson;
        out.summaries.push_back({stream, m.eligibleCount, m.excludedTotal,
                                 nlohmann::json{{"coverage", measuredValue(m.coverage)}, {"inconsistent", m.coverageInconsistent}},
                                 nlohmann::json{{"avgFps", measuredValue(m.avgFps)}, {"onePercentLowFps", measuredValue(m.low1PercentFps)},
                                                {"full", std::move(full)}, {"hitches", std::move(hitchJson)}}});
        // app_frame carries the busy times the rules need; app_present is the fallback, displayed the last resort.
        const auto rank = [](FrameDomain d) { return d == FrameDomain::AppFrame ? 0 : d == FrameDomain::AppPresent ? 1 : d == FrameDomain::Displayed ? 2 : 3; };
        if (rank(stream.domain) < 3 && (!primary || rank(stream.domain) < rank(streams.value()[*primary].domain))) primary = series.size();
        series.push_back(std::move(fs.value()));
        hitchReports.push_back(std::move(hitches.value()));
    }

    SessionContext context;
    context.sessionId = id.toString();
    context.detailedThreads = false;
    context.capMode = conditions.capMode;
    if (conditions.capMode == CapMode::Capped && conditions.fpsCap.value) context.capFps = static_cast<double>(*conditions.fpsCap.value);
    else if (conditions.vsync.value == OnOffUnknown::On && conditions.displayRefreshHz.value) context.capFps = *conditions.displayRefreshHz.value;

    std::optional<double> physicalRam;
    std::string luid;
    if (s.snapshotId) {
        LUDORIS_TRY(snapshot, storage::snapshots::get(db, *s.snapshotId));
        const auto& installed = snapshot.value().memory.installedPhysicalBytes;
        if (installed.hasValue()) physicalRam = static_cast<double>(*installed.value);
        for (const auto& gpu : snapshot.value().gpus)
            if (s.adapterKey && gpu.adapterKey == *s.adapterKey && gpu.dedicatedVramBytes.hasValue())
                context.deviceVramCapacityBytes = static_cast<double>(*gpu.dedicatedVramBytes.value);
    }
    if (s.framesLost && s.framesReceived && *s.framesReceived + *s.framesLost > 0)
        context.lossShare = static_cast<double>(*s.framesLost) / static_cast<double>(*s.framesReceived + *s.framesLost);

    std::vector<WindowFeatures> windows;
    std::vector<HitchContext> hitchContexts;
    nlohmann::json primaryDomain = nullptr;
    if (primary) {
        const auto& stream = streams.value()[*primary];
        primaryDomain = toString(stream.domain);
        if (stream.attribution.is_object()) {
            context.attributionVerified = stream.attribution.value("status", "") == "verified";
            if (stream.attribution.contains("evidence") && stream.attribution["evidence"].is_object())
                luid = stream.attribution["evidence"].value("selected_luid", "");
        }
        LUDORIS_TRY(busy, loadBusy(db, id, stream.sid));
        WindowInputs inputs{series[*primary], busy.value(), channels.value(), hitchReports[*primary].events,
                            s.adapterKey.value_or(""), luid, physicalRam, context.capFps, conditions.targetFps, selection};
        // Frames reaching the screen are compared with frames drawn, so only a separate displayed series counts.
        for (std::size_t i = 0; i < series.size(); ++i)
            if (i != *primary && streams.value()[i].domain == FrameDomain::Displayed) inputs.shown = &series[i];
        LUDORIS_TRY(result, buildWindows(inputs, config));
        out.model = buildModel(result.value().windows, result.value().rendered, result.value().presents, context.capFps, config);
        windows = std::move(result.value().windows);
        hitchContexts = std::move(result.value().hitches);
        context.hasFrames = !series[*primary].frames().empty();
        // Seen from the frames themselves, when the game does not mark them.
        context.generatedFramesPresent = std::count_if(windows.begin(), windows.end(),
                                                       [](const WindowFeatures& w) { return w.generatedShare.has_value(); }) >= 2;
        context.detailedThreads = result.value().detailedThreads;
        context.detailedIo = result.value().detailedIo;
        context.gpuBusyRatioMedian = result.value().gpuBusyRatioMedian;
        context.activeSeconds = result.value().activeSeconds;
        context.threadsSampled = !context.detailedThreads && std::any_of(windows.begin(), windows.end(), [](const WindowFeatures& w) {
            return w.busiestThreadCores.has_value();
        });
    }

    LUDORIS_TRY(observed, loadObservations(db, id, primary ? std::optional<std::int64_t>(streams.value()[*primary].sid)
                                                           : std::nullopt));
    if (!observed.value().displays.empty()) context.displayRefreshHz = observed.value().displays.back().refreshHz;
    if (const auto& p = observed.value().presentation) {
        context.windowModeText = windowModeText(p->mode);
        context.vsyncOn = vsyncOf(*p);
    }
    context.frameGenerationOn = conditions.frameGeneration.value == OnOffUnknown::On;
    context.generatedFramesPresent = context.generatedFramesPresent || std::any_of(series.begin(), series.end(), [](const FrameSeries& fs) {
        return std::any_of(fs.frames().begin(), fs.frames().end(),
                           [](const FrameRecord& f) { return f.frameType == FrameType::Generated; });
    });
    context.shaderCacheBytesGrown = observed.value().shaderCacheBytesGrown;
    context.shaderCacheFilesAdded = observed.value().shaderCacheFilesAdded;
    fillDetail(context, observed.value());

    out.outcomes = evaluateRules(RuleInputs{windows, hitchContexts, context, config});
    const auto configDocument = rulesConfigDocument(config);
    LUDORIS_TRY(configHash, sha256Hex(configDocument.dump()));
    LUDORIS_TRY(corroboration, staticCorroboration(db, s.buildId));

    nlohmann::json windowList = nlohmann::json::array();
    for (const auto& w : windows) {
        windowList.push_back({{"index", w.index}, {"startNs", w.startNs}, {"endNs", w.endNs}, {"evaluable", w.evaluable},
                              {"reason", w.notEvaluableReason}, {"frames", w.frames}, {"coverage", w.coverage},
                              {"medianMs", w.frames > 0 ? nlohmann::json(w.medianMs) : nlohmann::json(nullptr)},
                              {"capped", w.evaluable && windowIsCapped(w, config)}, {"slow", w.slow}});
    }
    nlohmann::json findingList = nlohmann::json::array();
    for (const auto& r : out.outcomes) {
        LUDORIS_TRY(findingId, derivedId("finding|" + id.toString() + "|" + r.ruleId + "|" + kRulesVersion));
        nlohmann::json j = r;
        j["id"] = findingId.value();
        j["ruleVersion"] = kRulesVersion;
        findingList.push_back(std::move(j));
    }
    out.document = nlohmann::json{
        {"schema", kAnalysisSchema},
        {"sessionId", id.toString()},
        {"versions", {{"metrics", kMetricsVersion}, {"hitch", kHitchVersion}, {"rules", kRulesVersion}}},
        {"percentileConvention", kPercentileConvention},
        {"rulesConfig", configDocument},
        {"rulesConfigHash", configHash.value()},
        {"primaryDomain", primaryDomain},
        {"sessionClass", sessionClass(windows, config)},
        {"metrics", metricsByDomain},
        {"hitches", hitchesByDomain},
        {"windows", windowList},
        {"findings", findingList},
        {"staticCorroboration", corroboration.value()},
    };
    return out;
}

Status persist(Connection& db, const SessionId& id, const Computed& c) {
    LUDORIS_TRY(tx, storage::Transaction::begin(db));
    LUDORIS_CHECK(deleteExisting(db, id));
    const std::int64_t now = nowUtcMicros();
    for (const auto& s : c.summaries) {
        LUDORIS_TRY(rowId, derivedId("summary|" + id.toString() + "|" + s.stream.id + "|" + std::string(kMetricsVersion)));
        LUDORIS_TRY(st, db.prepare("INSERT INTO summaries(id, session_id, stream_id, domain, selector, algorithm_version, eligible_count, "
                                   "excluded_count, coverage_json, metrics_json, created_utc) VALUES(?,?,?,?,?,?,?,?,?,?,?);"));
        st.value().bind(1, rowId.value()).bind(2, id.toString()).bind(3, s.stream.id).bind(4, std::string(toString(s.stream.domain)))
            .bind(5, std::string(storage::kWholeSessionSelector)).bind(6, std::string(kMetricsVersion)).bind(7, s.eligible)
            .bind(8, s.excluded).bind(9, s.coverage.dump()).bind(10, s.metrics.dump()).bind(11, now);
        LUDORIS_CHECK(st.value().run());
    }
    // The performance model, beside the summaries it was made with. Written even when empty, so it is not made again.
    if (!c.summaries.empty()) {
        const Computed::Summary* primary = &c.summaries.front();
        for (const auto& s : c.summaries)
            if (std::string(toString(s.stream.domain)) == c.document.value("primaryDomain", std::string())) primary = &s;
        LUDORIS_TRY(rowId, derivedId("model|" + id.toString() + "|" + std::string(kModelVersion)));
        LUDORIS_TRY(st, db.prepare("INSERT INTO summaries(id, session_id, stream_id, domain, selector, algorithm_version, eligible_count, "
                                   "excluded_count, coverage_json, metrics_json, created_utc) VALUES(?,?,?,?,?,?,?,?,?,?,?);"));
        st.value().bind(1, rowId.value()).bind(2, id.toString()).bind(3, primary->stream.id).bind(4, std::string(toString(primary->stream.domain)))
            .bind(5, std::string(kModelSelector)).bind(6, std::string(kModelVersion)).bind(7, c.model.frames)
            .bind(8, std::int64_t{0}).bind(9, std::string("{}")).bind(10, toJson(c.model).dump()).bind(11, now);
        LUDORIS_CHECK(st.value().run());
    }
    const auto& findings = c.document.at("findings");
    for (std::size_t i = 0; i < c.outcomes.size(); ++i) {
        const auto& r = c.outcomes[i];
        const std::string findingId = findings.at(i).at("id").get<std::string>();
        {
            LUDORIS_TRY(st, db.prepare("INSERT INTO findings(id, session_id, window_start_ns, window_end_ns, rule_id, rule_version, classification, "
                                       "severity, confidence, alternatives_json, retest_json, explanation_json, created_utc) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?);"));
            nlohmann::json retest = nlohmann::json::array();
            if (!r.retest.empty()) retest.push_back(r.retest);
            st.value().bind(1, findingId).bind(2, id.toString()).bind(3, r.startNs).bind(4, r.endNs).bind(5, r.ruleId)
                .bind(6, std::string(kRulesVersion)).bind(7, r.classification).bind(8, std::string(toString(r.severity)))
                .bind(9, std::string(toString(r.confidence))).bind(10, nlohmann::json(r.alternatives).dump()).bind(11, retest.dump())
                .bind(12, findings.at(i).dump()).bind(13, now);
            LUDORIS_CHECK(st.value().run());
        }
        for (std::size_t e = 0; e < r.evidence.size(); ++e) {
            const auto& ev = r.evidence[e];
            LUDORIS_TRY(evidenceId, derivedId("evidence|" + findingId + "|" + std::to_string(e)));
            LUDORIS_TRY(st, db.prepare("INSERT INTO evidence(id, session_id, source, source_version, scope, channel_ref, interval_start_ns, "
                                       "interval_end_ns, observed_json, statistic, status, method, confidence_basis) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?);"));
            const nlohmann::json observed{{"value", ev.value}, {"unit", ev.unit}};
            st.value().bind(1, evidenceId.value()).bind(2, id.toString()).bind(3, ev.source).bind(4, std::string()).bind(5, ev.scope)
                .bind(6, ev.metric).bind(7, ev.startNs).bind(8, ev.endNs).bind(9, observed.dump()).bind(10, ev.statistic)
                .bind(11, std::string("ok")).bind(12, std::string(kEvidenceMethodPrefix) + r.ruleId + "@" + kRulesVersion)
                .bind(13, std::string(toString(r.confidence)));
            LUDORIS_CHECK(st.value().run());
            LUDORIS_TRY(link, db.prepare("INSERT INTO finding_evidence(finding_id, evidence_id, role) VALUES(?,?,?);"));
            link.value().bind(1, findingId).bind(2, evidenceId.value()).bind(3, std::string(ev.supporting ? "supporting" : "contradicting"));
            LUDORIS_CHECK(link.value().run());
        }
    }
    return tx.value().commit();
}

Result<nlohmann::json> evidenceRows(Connection& db, const std::string& where, const std::string& key) {
    LUDORIS_TRY(st, db.prepare("SELECT e.id, e.source, e.scope, e.channel_ref, e.statistic, e.interval_start_ns, e.interval_end_ns, "
                               "e.observed_json, e.status, e.method, " + where + " ORDER BY e.method, e.interval_start_ns, e.id;"));
    st.value().bind(1, key);
    nlohmann::json out = nlohmann::json::array();
    for (;;) {
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) break;
        out.push_back({{"id", st.value().text(0)}, {"source", st.value().text(1)}, {"scope", st.value().text(2)},
                       {"metric", st.value().text(3)}, {"statistic", st.value().text(4)}, {"startNs", st.value().i64(5)},
                       {"endNs", st.value().i64(6)}, {"observed", nlohmann::json::parse(st.value().text(7), nullptr, false)},
                       {"status", st.value().text(8)}, {"method", st.value().text(9)}, {"role", st.value().text(10)}});
    }
    return out;
}

}  // namespace

Result<nlohmann::json> DiagnosticService::analyze(const SessionId& session, storage::Store* readFrom) {
    std::optional<storage::Store::Guard> guard;
    guard.emplace(readFrom ? *readFrom : store_);
    LUDORIS_TRY(computed, compute(guard->db(), session, config_));
    if (!store_.readOnly()) {
        if (readFrom && readFrom != &store_) {
            guard.reset();
            guard.emplace(store_);
        }
        LUDORIS_CHECK(persist(guard->db(), session, computed.value()));
    }
    return computed.value().document;
}

Result<std::optional<PerformanceModel>> loadModel(storage::Connection& db, const SessionId& session) {
    LUDORIS_TRY(st, db.prepare("SELECT metrics_json FROM summaries WHERE session_id = ? AND selector = ? AND algorithm_version = ?;"));
    st.value().bind(1, session.toString()).bind(2, std::string(kModelSelector)).bind(3, std::string(kModelVersion));
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return std::optional<PerformanceModel>{};
    return modelFromJson(nlohmann::json::parse(st.value().text(0), nullptr, false));
}

Result<nlohmann::json> DiagnosticService::findings(const SessionId& session) {
    auto guard = store_.lock();
    LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
    (void)row;
    LUDORIS_TRY(st, guard.db().prepare("SELECT explanation_json FROM findings WHERE session_id = ? ORDER BY rule_id;"));
    st.value().bind(1, session.toString());
    nlohmann::json out = nlohmann::json::array();
    for (;;) {
        LUDORIS_TRY(step, st.value().step());
        if (!step.value()) break;
        out.push_back(nlohmann::json::parse(st.value().text(0), nullptr, false));
    }
    // A clear guided experiment that used this recording raises the finding it tested (DIAGNOSTICS.md, controlled
    // retest). Applied when reading, so analyzing the recording again keeps it.
    // A database opened read-only before its upgrade has no such table; its findings are shown as they are.
    auto agreed = guard.db().prepare("SELECT question FROM experiments WHERE (baseline_session_id = ?1 OR candidate_session_id = ?1) "
                                     "AND json_extract(verdict_json, '$.clear') AND json_extract(verdict_json, '$.supports');");
    if (!agreed) return out;
    agreed.value().bind(1, session.toString());
    static const std::map<std::string, std::vector<std::string>> tested = {
        {"gpu_limit", {"D01"}}, {"cpu_limit", {"D02", "D03"}}, {"vram", {"D05"}}, {"loading", {"D06"}}, {"shader", {"D08"}},
        {"memory_growth", {"D09"}}, {"display_cap", {"D11", "D13"}}, {"interference", {"D12", "D15"}}};
    for (;;) {
        LUDORIS_TRY(step, agreed.value().step());
        if (!step.value()) break;
        const auto rules = tested.find(agreed.value().text(0));
        if (rules == tested.end()) continue;
        for (auto& f : out) {
            if (!f.is_object() || f.value("state", "") != "triggered" || f.value("confidence", "") != "possible") continue;
            if (std::find(rules->second.begin(), rules->second.end(), f.value("ruleId", "")) == rules->second.end()) continue;
            f["confidence"] = "likely";
            f["confirmedByExperiment"] = true;
            f["plain"] = f.value("plain", std::string()) + " A guided experiment with this recording agreed.";
        }
    }
    return out;
}

Result<nlohmann::json> DiagnosticService::explain(const std::string& findingId) {
    auto guard = store_.lock();
    nlohmann::json out;
    {
        LUDORIS_TRY(st, guard.db().prepare("SELECT explanation_json, session_id FROM findings WHERE id = ?;"));
        st.value().bind(1, findingId);
        LUDORIS_TRY(step, st.value().step());
        if (!step.value())
            return makeError(ErrorCode::NotFound, Subsystem::Analysis, "No finding has that id (run `sessions analyze` first).");
        out["finding"] = nlohmann::json::parse(st.value().text(0), nullptr, false);
        out["sessionId"] = st.value().text(1);
    }
    LUDORIS_TRY(rows, evidenceRows(guard.db(), "f.role FROM finding_evidence f JOIN evidence e ON e.id = f.evidence_id WHERE f.finding_id = ?", findingId));
    out["evidence"] = rows.value();
    return out;
}

Result<nlohmann::json> DiagnosticService::retests(const SessionId& session) {
    LUDORIS_TRY(all, findings(session));
    nlohmann::json out = nlohmann::json::array();
    for (const auto& f : all.value())
        if (f.value("state", "") == "triggered" && !f.value("retest", "").empty())
            out.push_back({{"ruleId", f["ruleId"]}, {"findingId", f["id"]}, {"retest", f["retest"]}});
    return out;
}

Result<nlohmann::json> DiagnosticService::evidence(const SessionId& session) {
    auto guard = store_.lock();
    LUDORIS_TRY(row, storage::sessions::get(guard.db(), session));
    (void)row;
    return evidenceRows(guard.db(), "'recorded' FROM evidence e WHERE e.session_id = ?", session.toString());
}

}  // namespace ludoris::analysis
