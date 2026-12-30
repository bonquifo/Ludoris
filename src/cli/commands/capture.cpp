// `capture preflight|start` and `sessions list|show|recover|crosscheck`. A capture only ever waits for the player's own game process;
// the CLI never launches anything. Ctrl+C stops the capture and saves what was recorded.
#include "../commands.h"
#include "../store_access.h"
#include "../../capture/capture_service.h"
#include "../../analysis/crosscheck/crosscheck.h"
#include "../../application/capture_setup.h"
#include "../../application/protection_policy.h"
#include "../../application/settings_capture.h"
#include "../../platform/qpc.h"
#include "../../storage/preferences.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace ludoris::cli {

namespace {

bool parseId(CliContext& ctx, const std::string& command, const std::string& text, GameId& out) {
    auto id = GameId::parse(text);
    if (!id) {
        fail(ctx, command, makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + text + "' is not a valid game id."));
        return false;
    }
    out = *id;
    return true;
}

struct CaptureArgs {
    std::string game, adapter, route, routeNotes, conditionsJson;
    int attachPid = 0;
    int armTimeout = 600, limitSeconds = 0, spoolMaxMb = 2048, intervalMs = 1000;
    bool retainRaw = false, detailed = false, acceptTrace = false;
};

void addCaptureOptions(CLI::App* cmd, const std::shared_ptr<CaptureArgs>& a) {
    cmd->add_option("--game", a->game, "Game id (see `games list`)")->required();
    cmd->add_option("--adapter", a->adapter, "Adapter key (see `hardware adapters`); default: your choice, else the only NVIDIA card");
    cmd->add_option("--attach-pid", a->attachPid, "Capture an already running process (its program file must be the game's)");
    cmd->add_option("--route", a->route, "Route/scenario name used to match comparable sessions");
    cmd->add_option("--route-notes", a->routeNotes, "Free-text notes about the route");
    cmd->add_option("--conditions", a->conditionsJson, "Test conditions as JSON text, or @file.json");
    cmd->add_option("--arm-timeout", a->armTimeout, "Seconds to wait for the game to start (5-3600)");
    cmd->add_option("--limit-seconds", a->limitSeconds, "Recording limit in seconds (5-7200); 0, the default, records until the game closes");
    cmd->add_option("--spool-max-mb", a->spoolMaxMb, "Capture storage cap in MiB (8-4096)");
    cmd->add_option("--interval-ms", a->intervalMs, "Sensor interval in milliseconds (250-10000)");
    cmd->add_flag("--retain-raw", a->retainRaw, "Keep the raw PresentMon CSV as an artifact");
    cmd->add_flag("--detailed", a->detailed, "Also run the opt-in detailed ETW trace (needs --accept-system-trace)");
    cmd->add_flag("--accept-system-trace", a->acceptTrace, "Accept that ETW listens system-wide and is filtered to the game in memory");
}

Result<CaptureRequest> buildRequest(CliContext& ctx, storage::Store& store, inventory::HardwareService& hw, const CaptureArgs& a) {
    CaptureRequest r;
    auto id = GameId::parse(a.game);
    if (!id) return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + a.game + "' is not a valid game id.");
    r.gameId = *id;
    std::optional<std::string> preferred;
    {
        storage::PreferenceService prefs(store);
        auto p = prefs.get("hardware.selected_adapter");
        if (p && p.value().value.is_string()) preferred = p.value().value.get<std::string>();
    }
    auto adapter = capture::chooseCaptureAdapter(hw, a.adapter.empty() ? std::nullopt : std::optional<std::string>(a.adapter), preferred);
    if (!adapter) return adapter.error();
    r.adapterId = adapter.value().adapterKey;
    if (a.attachPid > 0) r.attachPid = static_cast<std::uint32_t>(a.attachPid);
    r.armTimeoutSeconds = a.armTimeout;
    // A detailed trace grows very fast, so without an explicit limit it keeps its own short one.
    r.recordLimitSeconds = a.detailed && a.limitSeconds == 0 ? application::CaptureLimits{}.detailedLimitSeconds : a.limitSeconds;
    r.maxSpoolBytes = static_cast<std::int64_t>(a.spoolMaxMb) * 1024 * 1024;
    r.sampleIntervalMs = a.intervalMs;
    r.retainRaw = a.retainRaw;
    if (a.detailed) {
        r.kind = SessionKind::Detailed;
        r.scopes.detailedTrace = true;
        r.scopes.acceptedSystemTraceDisclosure = a.acceptTrace;
    }
    if (!a.conditionsJson.empty()) {
        std::string text = a.conditionsJson;
        if (text[0] == '@') {
            std::ifstream in(pathFromUtf8(text.substr(1)), std::ios::binary);
            if (!in) return makeError(ErrorCode::NotFound, Subsystem::Cli, "The conditions file could not be read.");
            std::stringstream ss;
            ss << in.rdbuf();
            text = ss.str();
        }
        auto j = nlohmann::json::parse(text, nullptr, false);
        if (j.is_discarded() || !j.is_object())
            return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "The conditions are not a valid JSON object.");
        try {
            r.conditions = j.get<TestConditions>();
        } catch (const std::exception& e) {
            return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "The conditions do not match the schema.", e.what());
        }
    }
    if (!a.route.empty()) r.conditions.routeId = a.route;
    if (!a.routeNotes.empty()) r.conditions.routeNotes = a.routeNotes;
    r.threadSkipReason = application::planProtection(application::protectionState(store, r.gameId)).threadSkipReason;
    (void)ctx;
    return r;
}

nlohmann::json sessionJson(const storage::SessionRow& s) {
    return nlohmann::json{{"id", s.id},
                          {"gameId", s.gameId},
                          {"buildId", s.buildId ? nlohmann::json(*s.buildId) : nlohmann::json(nullptr)},
                          {"snapshotId", s.snapshotId ? nlohmann::json(*s.snapshotId) : nlohmann::json(nullptr)},
                          {"kind", s.kind},
                          {"state", s.state},
                          {"stopReason", s.stopReason},
                          {"completeness", s.completeness},
                          {"startUtc", s.startUtc ? nlohmann::json(*s.startUtc) : nlohmann::json(nullptr)},
                          {"endUtc", s.endUtc ? nlohmann::json(*s.endUtc) : nlohmann::json(nullptr)},
                          {"activeDurationNs", s.activeDurationNs ? nlohmann::json(*s.activeDurationNs) : nlohmann::json(nullptr)},
                          {"framesReceived", s.framesReceived ? nlohmann::json(*s.framesReceived) : nlohmann::json(nullptr)},
                          {"framesLost", s.framesLost ? nlohmann::json(*s.framesLost) : nlohmann::json(nullptr)},
                          {"framesDropped", s.framesDropped ? nlohmann::json(*s.framesDropped) : nlohmann::json(nullptr)},
                          {"adapterKey", s.adapterKey ? nlohmann::json(*s.adapterKey) : nlohmann::json(nullptr)},
                          {"conditions", s.conditions},
                          {"captureProfile", s.captureProfile},
                          {"providerVersions", s.providerVersions},
                          {"clock", s.clock}};
}

}  // namespace

void registerCapture(CLI::App& app, CliContext& ctx) {
    auto* cap = app.add_subcommand("capture", "Record a gameplay session of a game you start yourself.");
    cap->require_subcommand(1);

    // ---- preflight ----
    {
        auto* cmd = cap->add_subcommand("preflight", "Check whether a capture could start now. Starts and launches nothing.");
        auto a = std::make_shared<CaptureArgs>();
        addCaptureOptions(cmd, a);
        cmd->callback([&ctx, a] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "capture preflight", store.error());
            auto hw = std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders());
            auto req = buildRequest(ctx, *store.value(), *hw, *a);
            if (!req) return fail(ctx, "capture preflight", req.error());
            capture::CaptureService svc(application::captureDeps(*store.value(), hw));
            const auto report = svc.preflight(req.value());
            ctx.exitCode = emitSuccess("capture preflight", report);
        });
    }

    // ---- start ----
    {
        auto* cmd = cap->add_subcommand("start", "Arm a capture and wait for the game; Ctrl+C stops and saves. The game is never launched by Ludoris.");
        auto a = std::make_shared<CaptureArgs>();
        addCaptureOptions(cmd, a);
        cmd->callback([&ctx, a] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "capture start", store.error());
            // Startup recovery: leftover staging from an earlier crash is reconciled before a new capture begins.
            (void)capture::reconcileStaging(*store.value());
            auto hw = std::make_shared<inventory::HardwareService>(inventory::HardwareService::makeSystemProviders());
            auto req = buildRequest(ctx, *store.value(), *hw, *a);
            if (!req) return fail(ctx, "capture start", req.error());
            capture::CaptureService svc(application::captureDeps(*store.value(), hw));
            std::atomic<int> lastState{-1};
            svc.setStatusListener([&lastState](const CaptureStatus& s) {
                const int st = static_cast<int>(s.state);
                if (lastState.exchange(st) != st) {
                    std::string msg = "capture: " + std::string(toString(s.state));
                    if (s.process) msg += " (pid " + std::to_string(s.process->pid) + ")";
                    hint(msg);
                }
            });
            hint(application::protectionText(application::planProtection(application::protectionState(*store.value(), req.value().gameId))));
            auto id = svc.arm(req.value());
            if (!id) return fail(ctx, "capture start", id.error());
            hint("Armed. Start the game yourself; Ludoris never launches it. Press Ctrl+C to stop" +
                 std::string(a->attachPid > 0 ? "." : " waiting or to stop and save."));
            bool stopRequested = false;
            auto out = svc.wait([&] {
                if (ctx.stop.stop_requested() && !stopRequested) {
                    stopRequested = true;
                    (void)svc.stop(StopReason::UserStop);
                }
            });
            if (!out) return fail(ctx, "capture start", out.error());
            const auto& o = out.value();
            if (o.state == CaptureState::Failed && o.error) return fail(ctx, "capture start", *o.error);
            ctx.exitCode = emitSuccess("capture start", o);
        });
    }
}

void registerSessions(CLI::App& app, CliContext& ctx) {
    auto* ses = app.add_subcommand("sessions", "List, show and recover recorded sessions.");
    ses->require_subcommand(1);

    {
        auto* cmd = ses->add_subcommand("list", "List the recorded sessions of a game (newest first).");
        auto game = std::make_shared<std::string>();
        cmd->add_option("--game", *game, "Game id")->required();
        cmd->callback([&ctx, game] {
            GameId id;
            if (!parseId(ctx, "sessions list", *game, id)) return;
            auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, "sessions list", store.error());
            auto g = store.value()->lock();
            auto rows = storage::sessions::forGame(g.db(), id);
            if (!rows) return fail(ctx, "sessions list", rows.error());
            nlohmann::json items = nlohmann::json::array();
            for (const auto& s : rows.value()) {
                auto j = sessionJson(s);
                j.erase("conditions"); j.erase("captureProfile"); j.erase("providerVersions"); j.erase("clock");
                items.push_back(std::move(j));
            }
            ctx.exitCode = emitSuccess("sessions list", nlohmann::json{{"items", items}});
        });
    }
    {
        auto* cmd = ses->add_subcommand("show", "Show one session with its stream and sensor counts.");
        auto sid = std::make_shared<std::string>();
        cmd->add_option("id", *sid, "Session id")->required();
        cmd->callback([&ctx, sid] {
            auto id = SessionId::parse(*sid);
            if (!id) return fail(ctx, "sessions show", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *sid + "' is not a valid session id."));
            auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, "sessions show", store.error());
            auto g = store.value()->lock();
            auto row = storage::sessions::get(g.db(), *id);
            if (!row) return fail(ctx, "sessions show", row.error());
            auto j = sessionJson(row.value());
            auto frames = storage::capture_rows::frameCount(g.db(), *id);
            auto sensors = storage::capture_rows::sensorCount(g.db(), *id);
            j["frameRows"] = frames ? nlohmann::json(frames.value()) : nlohmann::json(nullptr);
            j["sensorRows"] = sensors ? nlohmann::json(sensors.value()) : nlohmann::json(nullptr);
            nlohmann::json streams = nlohmann::json::array();
            if (auto st = g.db().prepare("SELECT swapchain_key, domain, attribution_json, (SELECT COUNT(*) FROM frame_intervals f WHERE f.stream_sid = s.sid), "
                                         "(SELECT COUNT(*) FROM frame_intervals f WHERE f.stream_sid = s.sid AND f.display_result = 'dropped') "
                                         "FROM session_streams s WHERE session_id = ? ORDER BY sid;")) {
                st.value().bind(1, id->toString());
                while (true) {
                    auto step = st.value().step();
                    if (!step || !step.value()) break;
                    streams.push_back({{"swapchainKey", st.value().text(0)}, {"domain", st.value().text(1)},
                                       {"attribution", nlohmann::json::parse(st.value().text(2), nullptr, false)},
                                       {"frames", st.value().i64(3)},
                                       // Drawn but never shown on screen.
                                       {"neverShownShare", st.value().i64(3) > 0 ? nlohmann::json(static_cast<double>(st.value().i64(4)) /
                                                                                                  static_cast<double>(st.value().i64(3)))
                                                                                 : nlohmann::json(nullptr)}});
                }
            }
            j["streams"] = streams;
            ctx.exitCode = emitSuccess("sessions show", j);
        });
    }
    {
        auto* cmd = ses->add_subcommand("crosscheck", "Compare a session's frame statistics with a PresentMon or FrameView CSV log you recorded yourself (read-only, offline).");
        auto sid = std::make_shared<std::string>();
        auto file = std::make_shared<std::string>();
        auto pid = std::make_shared<std::uint64_t>(0);
        auto swapchain = std::make_shared<std::string>();
        cmd->add_option("id", *sid, "Session id")->required();
        cmd->add_option("--external", *file, "PresentMon or FrameView per-frame CSV log (never copied or stored)")->required();
        cmd->add_option("--pid", *pid, "Process id of the stream to use in the external log (default: the stream with the most presents)");
        cmd->add_option("--swapchain-key", *swapchain, "Swap-chain key of the Ludoris stream to use (default: the busiest stream of each domain)");
        cmd->callback([&ctx, sid, file, pid, swapchain] {
            constexpr const char* kName = "sessions crosscheck";
            auto id = SessionId::parse(*sid);
            if (!id) return fail(ctx, kName, makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *sid + "' is not a valid session id."));
            std::ifstream in(std::filesystem::path(*file), std::ios::binary);
            if (!in) return fail(ctx, kName, makeError(ErrorCode::NotFound, Subsystem::Cli, "The external log file could not be opened."));
            auto log = analysis::external::parseExternalFrameLog(in);
            if (!log) return fail(ctx, kName, log.error());
            auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, kName, store.error());
            analysis::crosscheck::CrosscheckOptions options;
            if (*pid != 0) options.externalProcessId = *pid;
            if (!swapchain->empty()) options.swapchainKey = *swapchain;
            auto g = store.value()->lock();
            auto result = analysis::crosscheck::crosscheckSession(g.db(), *id, log.value(), options);
            if (!result) return fail(ctx, kName, result.error());
            nlohmann::json out = result.value();
            out["externalReport"] = log.value().report;
            out["externalMetadata"] = log.value().metadata;
            ctx.exitCode = emitSuccess(kName, out);
        });
    }
    {
        auto* cmd = ses->add_subcommand("recover", "Reconcile leftover capture staging after a crash; with an id, finalize that interrupted session as partial.");
        auto sid = std::make_shared<std::string>();
        cmd->add_option("id", *sid, "Interrupted session id (omit to only reconcile)");
        cmd->callback([&ctx, sid] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "sessions recover", store.error());
            auto rep = capture::reconcileStaging(*store.value());
            if (!rep) return fail(ctx, "sessions recover", rep.error());
            nlohmann::json out{{"markedInterrupted", rep.value().markedInterrupted},
                               {"pendingWithoutStaging", rep.value().pendingWithoutStaging},
                               {"stagingRemovedCommitted", rep.value().stagingRemovedCommitted},
                               {"orphansRemoved", rep.value().orphansRemoved},
                               {"skippedLive", rep.value().skippedLive},
                               {"errors", rep.value().errors}};
            if (!sid->empty()) {
                auto id = SessionId::parse(*sid);
                if (!id) return fail(ctx, "sessions recover", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *sid + "' is not a valid session id."));
                auto r = capture::recoverInterruptedSession(*store.value(), *id);
                if (!r) return fail(ctx, "sessions recover", r.error());
                out["recovered"] = {{"id", *id}, {"frames", r.value().frames}, {"sensorSamples", r.value().sensorSamples},
                                    {"events", r.value().events}, {"completeness", r.value().completeness}};
            } else if (!rep.value().markedInterrupted.empty()) {
                hint("Interrupted sessions found; run `sessions recover <id>` to keep their data as partial sessions.");
            }
            ctx.exitCode = emitSuccess("sessions recover", out);
        });
    }
}

}  // namespace ludoris::cli
