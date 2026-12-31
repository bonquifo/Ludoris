#include "session_finalizer.h"

#include "../platform/qpc.h"
#include "../platform/sha256.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"
#include "capture_spool.h"
#include "../storage/packed.h"

#include <windows.h>

#include <fstream>
#include <map>

namespace ludoris::capture {

namespace {

using namespace storage;

struct Validation {
    spool::ScanInfo frames, sensors, events;
};

Result<spool::ScanInfo> scanFile(const std::filesystem::path& file, spool::FileKind kind, const spool::RecordFn& fn) {
    return spool::scan(file, kind, fn);
}

// Pass 1: every record of every intact block must decode.
Result<Validation> validate(const std::filesystem::path& dir) {
    Validation v;
    std::optional<Error> bad;
    auto note = [&](const Error& e) { if (!bad) bad = e; };

    auto f = scanFile(dir / kFramesSpoolName, spool::FileKind::Frames, [&](std::uint8_t t, std::string_view b) {
        if (t == spool::tag::kDefinition) { if (auto r = spool::decodeStreamDefinition(b); !r) note(r.error()); }
        else if (t == spool::tag::kData) { if (auto r = spool::decodeFrame(b); !r) note(r.error()); }
    });
    if (!f) return f.error();
    auto s = scanFile(dir / kSensorsSpoolName, spool::FileKind::Sensors, [&](std::uint8_t t, std::string_view b) {
        if (t == spool::tag::kDefinition) { if (auto r = spool::decodeChannelDefinition(b); !r) note(r.error()); }
        else if (t == spool::tag::kData) { if (auto r = spool::decodeSensor(b); !r) note(r.error()); }
    });
    if (!s) return s.error();
    auto e = scanFile(dir / kEventsSpoolName, spool::FileKind::Events, [&](std::uint8_t, std::string_view b) {
        if (auto r = spool::decodeEvent(b); !r) note(r.error());
    });
    if (!e) return e.error();
    if (bad) return *bad;
    v.frames = f.value();
    v.sensors = s.value();
    v.events = e.value();
    return v;
}

std::filesystem::path stagingPathFor(const DataRoot& root, const SessionId& id) {
    return root.dir(Dir::SessionsStaging) / std::filesystem::path(id.toString());
}

nlohmann::json readJsonFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return nlohmann::json::object();
    auto j = nlohmann::json::parse(in, nullptr, false);
    return j.is_discarded() ? nlohmann::json::object() : j;
}

void patchManifestCommitted(const std::filesystem::path& dir, const FinalizeReport& r) {
    auto m = readJsonFile(dir / kManifestName);
    m["state"] = "committed";
    m["committed"] = {{"frames", r.frames}, {"sensorSamples", r.sensorSamples}, {"events", r.events}, {"completeness", r.completeness}};
    const auto tmp = dir / L"manifest.json.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << m.dump(2);
    }
    MoveFileExW(tmp.c_str(), (dir / kManifestName).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool processAlive(std::int64_t pid, std::int64_t creation) {
    UniqueHandle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, static_cast<DWORD>(pid)));
    if (!h) return false;
    FILETIME c, e, k, u;
    if (!GetProcessTimes(h.get(), &c, &e, &k, &u)) return false;
    const std::int64_t created = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
    if (created != creation) return false;
    return WaitForSingleObject(h.get(), 0) != WAIT_OBJECT_0;
}

bool isPending(CaptureState s) {
    return s == CaptureState::Preflight || s == CaptureState::Armed || s == CaptureState::Recording || s == CaptureState::Stopping ||
           s == CaptureState::Finalizing;
}

// Conditions the player left unknown, from what was read while recording. Stored values are never changed, and a
// document that cannot be read stays as it is.
void fillConditions(nlohmann::json& stored, const std::optional<nlohmann::json>& detected, std::optional<double> refreshHz) {
    if (!detected && !refreshHz) return;
    try {
        TestConditions conditions;
        if (!stored.empty()) from_json(stored, conditions);
        TestConditions from;
        if (detected) from_json(*detected, from);
        if (refreshHz && *refreshHz > 0) {
            TestConditions measured;
            measured.displayRefreshHz = Sourced<double>{*refreshHz, ValueSource::Detected, "measured"};
            fillUnknown(conditions, measured);
        }
        fillUnknown(conditions, from);
        to_json(stored, conditions);
    } catch (const std::exception&) {
        // A damaged document is left for the reader to report.
    }
}

Status removeStaging(const DataRoot& root, const std::filesystem::path& dir) {
    auto owned = root.resolve(dir);
    if (!owned) return owned.error();
    auto r = root.removeTree(owned.value());
    if (!r) return r.error();
    return Ok();
}

}  // namespace

Result<FinalizeReport> finalizeSession(Store& store, const FinalizeSpec& spec) {
    const auto dir = stagingPathFor(store.root(), spec.session);
    LUDORIS_TRY(validated, validate(dir));
    const Validation& v = validated.value();

    FinalizeReport report;
    report.framesTornTail = v.frames.tornTail;
    report.sensorsTornTail = v.sensors.tornTail;
    report.eventsTornTail = v.events.tornTail;

    const auto manifest = readJsonFile(dir / kManifestName);
    const auto& counters = manifest.contains("counters") ? manifest["counters"] : nlohmann::json::object();
    const bool lossy = manifest.value("incomplete", false) || v.frames.tornTail || v.sensors.tornTail || v.events.tornTail;
    report.completeness = spec.completeness;
    if (lossy && spec.completeness == "complete") report.completeness = "partial";

    // A retained raw file is hashed before the transaction; it is moved after the commit.
    std::optional<ArtifactRow> raw;
    const auto rawPath = dir / kRawCsvName;
    if (spec.retainRaw && std::filesystem::exists(rawPath)) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(rawPath, ec);
        auto hash = sha256FileHex(rawPath, std::stop_token{});
        if (!ec && hash) {
            ArtifactRow a;
            a.id = newId<ArtifactTag>();
            a.sessionId = spec.session;
            a.relpath = "sessions/committed/" + spec.session.toString() + "/" + kRawCsvName;
            a.kind = ArtifactKind::RawCsv;
            a.byteSize = static_cast<std::int64_t>(size);
            a.sha256 = hash.value();
            a.retention = ArtifactRetention::Keep;
            a.createdUtc = UtcMicros{utcNowMicros()};
            raw = a;
        }
    }

    {
        auto guard = store.lock();
        Connection& db = guard.db();
        LUDORIS_TRY(tx, Transaction::begin(db));
        LUDORIS_TRY(row, sessions::get(db, spec.session));
        SessionRow s = row.value();
        LUDORIS_TRY(sid, sessions::sid(db, spec.session));
        // A previous, interrupted finalization may have left rows behind; the transaction rolled back, so none exist.

        std::optional<Error> failure;
        auto fail = [&](const Status& st) { if (!st && !failure) failure = st.error(); };

        std::map<std::uint32_t, std::int64_t> streamSid;
        std::map<std::uint32_t, std::int64_t> frameSeq;
        std::map<std::uint32_t, std::int64_t> channelSeq;
        std::map<std::uint32_t, PresentRunRow> presentRun;   // the run being built for each spool stream
        std::map<std::string, std::int64_t> factSeq;
        std::optional<nlohmann::json> detectedSettings;      // what the settings said when the recording began
        std::optional<double> measuredRefreshHz;             // of the screen under the game's window, last seen
        storage::packed::Writer writer(db, sid.value());     // frames and samples, in compressed blocks

        auto frames = spool::scan(dir / kFramesSpoolName, spool::FileKind::Frames, [&](std::uint8_t t, std::string_view b) {
            if (failure) return;
            if (t == spool::tag::kDefinition) {
                auto d = spool::decodeStreamDefinition(b);
                if (!d) return fail(d.error());
                StreamRow r;
                r.id = newUuid().toString();
                r.process = {{"pid", d.value().second.pid}, {"creationFiletime", d.value().second.creationFiletime}};
                r.swapchainKey = d.value().second.swapchainKey;
                r.domain = d.value().second.domain;
                r.attribution = spec.streamAttribution;
                auto id = capture_rows::insertStream(db, spec.session, r);
                if (!id) return fail(id.error());
                streamSid[d.value().first] = id.value();
                ++report.streams;
            } else if (t == spool::tag::kData) {
                auto d = spool::decodeFrame(b);
                if (!d) return fail(d.error());
                auto it = streamSid.find(d.value().stream);
                if (it == streamSid.end()) return fail(makeError(ErrorCode::IntegrityError, Subsystem::Capture, "A frame refers to an unknown stream."));
                FrameRow f;
                f.seq = frameSeq[d.value().stream]++;
                f.elapsedNs = d.value().elapsedNs;
                f.qpcTicks = d.value().qpcTicks;
                f.durationMs = d.value().durationMs < 0 ? 0 : d.value().durationMs;
                f.frameType = d.value().frameType;
                f.displayResult = d.value().outcome;
                f.cpuBusyMs = d.value().cpuBusyMs;
                f.cpuWaitMs = d.value().cpuWaitMs;
                f.gpuBusyMs = d.value().gpuBusyMs;
                f.gpuWaitMs = d.value().gpuWaitMs;
                f.inPresentApiMs = d.value().inPresentApiMs;
                f.untilDisplayedMs = d.value().untilDisplayedMs;
                f.gpuLatencyMs = d.value().gpuLatencyMs;
                f.gpuTimeMs = d.value().gpuTimeMs;
                f.animationErrorMs = d.value().animationErrorMs;
                f.pcLatencyMs = d.value().pcLatencyMs;
                f.hybridPresent = d.value().hybridPresent;
                fail(writer.add(it->second, f));
                ++report.frames;
                if (d.value().presentation) {
                    auto run = presentRun.find(d.value().stream);
                    if (run != presentRun.end() && run->second.info == *d.value().presentation) {
                        run->second.lastSeq = f.seq;
                    } else {
                        if (run != presentRun.end()) fail(capture_rows::insertPresentRun(db, it->second, run->second));
                        presentRun[d.value().stream] = PresentRunRow{f.seq, f.seq, *d.value().presentation};
                    }
                }
            }
        });
        if (!frames) return frames.error();
        for (const auto& [stream, run] : presentRun) fail(capture_rows::insertPresentRun(db, streamSid[stream], run));
        if (failure) return *failure;

        std::map<std::uint32_t, bool> channelKnown;
        auto sensors = spool::scan(dir / kSensorsSpoolName, spool::FileKind::Sensors, [&](std::uint8_t t, std::string_view b) {
            if (failure) return;
            if (t == spool::tag::kDefinition) {
                auto d = spool::decodeChannelDefinition(b);
                if (!d) return fail(d.error());
                ChannelRow c;
                c.channelId = d.value().first;
                c.scope = d.value().second.scope;
                c.entityId = d.value().second.entityId;
                c.metric = d.value().second.metric;
                c.unit = d.value().second.unit;
                c.source = d.value().second.source;
                fail(capture_rows::insertChannel(db, sid.value(), c));
                channelKnown[d.value().first] = true;
                ++report.channels;
            } else if (t == spool::tag::kData) {
                auto d = spool::decodeSensor(b);
                if (!d) return fail(d.error());
                if (!channelKnown.count(d.value().channel)) return fail(makeError(ErrorCode::IntegrityError, Subsystem::Capture, "A sample refers to an unknown channel."));
                SensorRow r;
                r.channelId = d.value().channel;
                r.seq = channelSeq[d.value().channel]++;
                r.startNs = d.value().startNs;
                r.endNs = d.value().endNs;
                r.value = d.value().value;
                r.status = d.value().status;
                r.reason = d.value().reason;
                fail(writer.add(r));
                ++report.sensorSamples;
            }
        });
        if (!sensors) return sensors.error();
        if (failure) return *failure;

        auto events = spool::scan(dir / kEventsSpoolName, spool::FileKind::Events, [&](std::uint8_t, std::string_view b) {
            if (failure) return;
            auto d = spool::decodeEvent(b);
            if (!d) return fail(d.error());
            if (d.value().kind.rfind(kFactPrefix, 0) == 0) {
                const std::string kind = d.value().kind.substr(std::char_traits<char>::length(kFactPrefix));
                if (kind.empty() || kind.size() > 48) return;
                if (kind == "conditions_detected") detectedSettings = d.value().detail;
                if (kind == "display" && d.value().detail.contains("refresh_hz") && d.value().detail["refresh_hz"].is_number())
                    measuredRefreshHz = d.value().detail["refresh_hz"].get<double>();
                fail(facts::insert(db, spec.session, FactRow{kind, factSeq[kind]++, d.value().detail}));
                return;
            }
            EventRow e;
            e.id = newUuid().toString();
            e.kind = d.value().kind;
            e.startNs = e.endNs = d.value().atNs;
            e.value = d.value().detail;
            fail(capture_rows::insertEvent(db, spec.session, e));
            ++report.events;
        });
        if (!events) return events.error();
        if (failure) return *failure;
        fail(writer.finish());

        if (raw) fail(artifacts::insert(db, *raw));
        if (failure) return *failure;

        fillConditions(s.conditions, detectedSettings, measuredRefreshHz);

        // The session row.
        s.state = spec.finalState;
        s.stopReason = spec.stopReason;
        s.endUtc = spec.endUtc;
        s.completeness = report.completeness;
        if (spec.activeDurationNs) s.activeDurationNs = spec.activeDurationNs;
        if (spec.framesReceived) s.framesReceived = spec.framesReceived;
        if (spec.framesLost) s.framesLost = spec.framesLost;
        s.framesDropped = spec.framesDropped ? spec.framesDropped : std::optional<std::int64_t>(counters.value("framesDropped", std::int64_t{0}));
        if (spec.adapterKey) s.adapterKey = spec.adapterKey;
        if (spec.targetPid) s.targetPid = spec.targetPid;
        if (spec.targetCreationFiletime) s.targetCreationFiletime = spec.targetCreationFiletime;
        auto keepOrReplace = [&](nlohmann::json& dst, const nlohmann::json& src) { if (!src.empty() || !spec.mergeIntoExisting) dst = src; };
        keepOrReplace(s.clock, spec.clock);
        keepOrReplace(s.providerVersions, spec.providerVersions);
        keepOrReplace(s.captureProfile, spec.captureProfile);
        s.updatedUtc = UtcMicros{utcNowMicros()};
        LUDORIS_CHECK(sessions::update(db, s));
        LUDORIS_CHECK(tx.value().commit());
    }

    // The data is committed. What follows only tidies up; failures leave a staging dir that recovery deletes.
    patchManifestCommitted(dir, report);
    if (raw) {
        auto& relDir = raw->relpath;
        auto target = store.root().resolveUtf8(relDir);
        std::error_code ec;
        if (target) {
            std::filesystem::create_directories(target.value().path().parent_path(), ec);
            std::filesystem::rename(rawPath, target.value().path(), ec);
        }
        if (!target || ec) {
            auto guard = store.lock();
            (void)artifacts::setStatus(guard.db(), raw->id, ArtifactStatus::Missing);
        } else {
            report.rawRetained = true;
        }
    }
    report.stagingRemoved = static_cast<bool>(removeStaging(store.root(), dir));
    return report;
}

Status discardSession(Store& store, const SessionId& id, CaptureState finalState, StopReason reason) {
    {
        auto guard = store.lock();
        LUDORIS_CHECK(sessions::setState(guard.db(), id, finalState, reason, UtcMicros{utcNowMicros()}, UtcMicros{utcNowMicros()}));
    }
    const auto dir = stagingPathFor(store.root(), id);
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return Ok();
    return removeStaging(store.root(), dir);
}

Result<RecoveryReport> reconcileStaging(Store& store) {
    RecoveryReport report;
    const auto stagingRoot = store.root().dir(Dir::SessionsStaging);
    std::error_code ec;
    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(stagingRoot, ec)) {
        if (entry.is_directory(ec)) dirs.push_back(entry.path());
    }
    std::map<std::string, bool> seen;
    for (const auto& dir : dirs) {
        const std::string name = pathToUtf8(dir.filename());
        seen[name] = true;
        auto id = SessionId::parse(name);
        std::optional<SessionRow> row;
        if (id) {
            auto guard = store.lock();
            auto r = sessions::get(guard.db(), *id);
            if (r) row = r.value();
        }
        if (!row) {
            if (auto s = removeStaging(store.root(), dir); s) report.orphansRemoved.push_back(name);
            else report.errors.push_back(name + ": " + s.error().technicalDetail);
            continue;
        }
        if (isPending(row->state)) {
            if (row->ownerPid && row->ownerCreationFiletime && processAlive(*row->ownerPid, *row->ownerCreationFiletime)) {
                report.skippedLive.push_back(*id);
                continue;
            }
            auto guard = store.lock();
            auto s = sessions::setState(guard.db(), *id, CaptureState::Interrupted, StopReason::Forced, std::nullopt, UtcMicros{utcNowMicros()});
            if (s) report.markedInterrupted.push_back(*id);
            else report.errors.push_back(name + ": " + s.error().technicalDetail);
            continue;
        }
        if (row->state == CaptureState::Interrupted) {
            // Interrupted with data in the database means finalization had already committed: tidy up. Without data the
            // staging directory is what `sessions recover` will finalize.
            std::int64_t frames = 0;
            {
                auto guard = store.lock();
                auto c = capture_rows::frameCount(guard.db(), *id);
                if (c) frames = c.value();
            }
            const auto manifest = readJsonFile(dir / kManifestName);
            if (frames > 0 || manifest.value("state", "") == "committed") {
                if (removeStaging(store.root(), dir)) report.stagingRemovedCommitted.push_back(*id);
            }
            continue;
        }
        // completed / canceled / discarded / failed with a staging dir: the transaction committed, only the delete is missing.
        if (auto s = removeStaging(store.root(), dir); s) report.stagingRemovedCommitted.push_back(*id);
        else report.errors.push_back(name + ": " + s.error().technicalDetail);
    }

    // Pending rows that never got a staging directory produced no data.
    std::vector<SessionRow> pending;
    {
        auto guard = store.lock();
        auto p = sessions::withStates(guard.db(), {CaptureState::Preflight, CaptureState::Armed, CaptureState::Recording,
                                                   CaptureState::Stopping, CaptureState::Finalizing});
        if (p) pending = p.value();
    }
    for (const auto& r : pending) {
        if (seen.count(r.id.toString())) continue;
        if (r.ownerPid && r.ownerCreationFiletime && processAlive(*r.ownerPid, *r.ownerCreationFiletime)) {
            report.skippedLive.push_back(r.id);
            continue;
        }
        auto guard = store.lock();
        if (sessions::setState(guard.db(), r.id, CaptureState::Interrupted, StopReason::Forced, std::nullopt, UtcMicros{utcNowMicros()}))
            report.pendingWithoutStaging.push_back(r.id);
    }
    return report;
}

Result<FinalizeReport> recoverInterruptedSession(Store& store, const SessionId& id) {
    SessionRow row;
    {
        auto guard = store.lock();
        LUDORIS_TRY(r, sessions::get(guard.db(), id));
        row = r.value();
    }
    if (row.state != CaptureState::Interrupted)
        return makeError(ErrorCode::InvalidState, Subsystem::Capture, "Only an interrupted session can be recovered.", std::string(toString(row.state)));
    const auto dir = stagingPathFor(store.root(), id);
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec))
        return makeError(ErrorCode::NotFound, Subsystem::Capture, "There is nothing left to recover for this session.", "no staging directory");
    FinalizeSpec spec;
    spec.session = id;
    spec.finalState = CaptureState::Interrupted;
    spec.stopReason = StopReason::Forced;
    spec.completeness = "partial";
    spec.endUtc = row.endUtc ? *row.endUtc : UtcMicros{utcNowMicros()};
    spec.retainRaw = true;
    return finalizeSession(store, spec);
}

}  // namespace ludoris::capture
