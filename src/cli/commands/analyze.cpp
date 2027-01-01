// `sessions analyze|metrics|timeline|findings|explain|evidence|flow|include|delete`: offline analysis of recorded sessions.
#include "../commands.h"
#include "../store_access.h"
#include "../../application/flow.h"
#include "../../application/game_analysis.h"
#include "../../application/settings_capture.h"
#include "../../analysis/compare/comparison_service.h"
#include "../../analysis/services/diagnostic_service.h"
#include "../../analysis/services/session_service.h"
#include "../../storage/repositories.h"

namespace ludoris::cli {

namespace {

bool parseSession(CliContext& ctx, const char* command, const std::string& text, SessionId& out) {
    auto id = SessionId::parse(text);
    if (!id) {
        fail(ctx, command, makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + text + "' is not a valid session id."));
        return false;
    }
    out = *id;
    return true;
}

// Registers `sessions <name> <id>` and runs `body` with an open store.
template <class Body>
void addSessionCommand(CliContext& ctx, CLI::App* ses, const char* name, const char* help, storage::OpenMode mode, Body body) {
    auto* cmd = ses->add_subcommand(name, help);
    auto sid = std::make_shared<std::string>();
    cmd->add_option("id", *sid, "Session id")->required();
    cmd->callback([&ctx, sid, name, mode, body] {
        const std::string command = std::string("sessions ") + name;
        SessionId id;
        if (!parseSession(ctx, command.c_str(), *sid, id)) return;
        auto store = openStore(ctx, mode);
        if (!store) return fail(ctx, command, store.error());
        Result<nlohmann::json> result = body(*store.value(), id);
        if (!result) return fail(ctx, command, result.error());
        ctx.exitCode = emitSuccess(command, result.value());
    });
}

}  // namespace

void registerAnalysis(CLI::App& app, CliContext& ctx) {
    auto* ses = app.get_subcommand("sessions");
    using storage::OpenMode;
    using storage::Store;
    addSessionCommand(ctx, ses, "analyze", "Compute frame statistics, hitches and findings for a finished session.", OpenMode::ReadWrite,
                      [](Store& store, const SessionId& id) { return analysis::DiagnosticService(store).analyze(id); });
    addSessionCommand(ctx, ses, "metrics", "Show the frame statistics of a finished session (computed, not stored).", OpenMode::ReadOnlyExisting,
                      [](Store& store, const SessionId& id) -> Result<nlohmann::json> {
                          LUDORIS_TRY(doc, analysis::DiagnosticService(store).analyze(id));
                          const auto& d = doc.value();
                          return nlohmann::json{{"primaryDomain", d["primaryDomain"]}, {"percentileConvention", d["percentileConvention"]},
                                                {"metrics", d["metrics"]}, {"hitches", d["hitches"]}};
                      });
    addSessionCommand(ctx, ses, "findings", "Show the stored findings of an analysed session.", OpenMode::ReadOnlyExisting,
                      [](Store& store, const SessionId& id) { return analysis::DiagnosticService(store).findings(id); });
    addSessionCommand(ctx, ses, "evidence", "Show every stored evidence item of an analysed session.", OpenMode::ReadOnlyExisting,
                      [](Store& store, const SessionId& id) { return analysis::DiagnosticService(store).evidence(id); });
    addSessionCommand(ctx, ses, "model", "Show the time per frame each part took, stretch by stretch.", OpenMode::ReadWrite,
                      [](Store& store, const SessionId& id) -> Result<nlohmann::json> {
                          LUDORIS_CHECK(analysis::ensureAnalyzed(store, id));
                          auto guard = store.lock();
                          LUDORIS_TRY(model, analysis::loadModel(guard.db(), id));
                          if (!model.value())
                              return makeError(ErrorCode::NotFound, Subsystem::Analysis, "This recording has no performance model.",
                                               "It has no frames left, or it came from another PC.");
                          return analysis::toJson(*model.value());
                      });
    addSessionCommand(ctx, ses, "settings", "Show the settings recorded when a session began.", OpenMode::ReadOnlyExisting,
                      [](Store& store, const SessionId& id) -> Result<nlohmann::json> {
                          LUDORIS_TRY(view, application::sessionSettings(store, id));
                          return nlohmann::json(view.value());
                      });
    addSessionCommand(ctx, ses, "facts", "Show what a session observed besides frames and sensor values.", OpenMode::ReadOnlyExisting,
                      [](Store& store, const SessionId& id) -> Result<nlohmann::json> {
                          auto guard = store.lock();
                          LUDORIS_TRY(row, storage::sessions::get(guard.db(), id));
                          (void)row;
                          LUDORIS_TRY(facts, storage::facts::forSession(guard.db(), id));
                          nlohmann::json out = nlohmann::json::array();
                          for (const auto& f : facts.value()) out.push_back({{"kind", f.kind}, {"seq", f.seq}, {"value", f.value}});
                          return out;
                      });
    {
        auto* cmd = ses->add_subcommand("timeline", "Frame times (min/max/mean buckets) and sensor channels on the session clock.");
        auto sid = std::make_shared<std::string>();
        auto request = std::make_shared<analysis::TimelineRequest>();
        cmd->add_option("id", *sid, "Session id")->required();
        cmd->add_option("--buckets", request->buckets, "Number of frame-time buckets (1-10000)");
        cmd->add_option("--from", request->fromSeconds, "Start of the range in seconds on the session clock");
        cmd->add_option("--to", request->toSeconds, "End of the range in seconds");
        cmd->add_option("--channel", request->channelPrefix, "Only sensor metrics starting with this text");
        cmd->callback([&ctx, sid, request] {
            SessionId id;
            if (!parseSession(ctx, "sessions timeline", *sid, id)) return;
            auto store = openStore(ctx, OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, "sessions timeline", store.error());
            auto result = analysis::SessionService(*store.value()).timeline(id, *request);
            if (!result) return fail(ctx, "sessions timeline", result.error());
            ctx.exitCode = emitSuccess("sessions timeline", result.value());
        });
    }
    {
        auto* cmd = ses->add_subcommand("flow", "Show how a recording's work moved through the PC: numbers per part, and what set the pace.");
        auto sid = std::make_shared<std::string>();
        auto from = std::make_shared<double>(0);
        auto to = std::make_shared<double>(0);
        auto slowest = std::make_shared<bool>(false);
        auto rule = std::make_shared<std::string>();
        cmd->add_option("id", *sid, "Session id")->required();
        auto* fromOpt = cmd->add_option("--from", *from, "Start of the range in seconds on the session clock");
        auto* toOpt = cmd->add_option("--to", *to, "End of the range in seconds")->needs(fromOpt);
        fromOpt->needs(toOpt);
        cmd->add_flag("--slowest", *slowest, "Only the seconds holding the slowest frames")->excludes(fromOpt);
        cmd->add_option("--finding", *rule, "Only while this rule applied, for example D06")->excludes(fromOpt)->excludes("--slowest");
        cmd->callback([&ctx, sid, from, to, slowest, rule, fromOpt] {
            SessionId id;
            if (!parseSession(ctx, "sessions flow", *sid, id)) return;
            // Writing is needed only for a session that has not been analysed yet.
            auto store = openStore(ctx, OpenMode::ReadWrite);
            if (!store) return fail(ctx, "sessions flow", store.error());
            application::FlowWindow window;
            if (fromOpt->count() > 0) window = {application::FlowWindow::Kind::Range, *from, *to, ""};
            else if (*slowest) window.kind = application::FlowWindow::Kind::Slowest;
            else if (!rule->empty()) window = {application::FlowWindow::Kind::Finding, 0, 0, *rule};
            auto view = application::loadFlow(*store.value(), id, window);
            if (!view) return fail(ctx, "sessions flow", view.error());
            ctx.exitCode = emitSuccess("sessions flow", nlohmann::json(view.value()));
        });
    }
    {
        auto* cmd = ses->add_subcommand("include", "Count a recording in its game's analysis (yes), or leave it out (no).");
        auto sid = std::make_shared<std::string>();
        auto answer = std::make_shared<std::string>();
        cmd->add_option("id", *sid, "Session id")->required();
        cmd->add_option("answer", *answer, "yes or no")->required()->check(CLI::IsMember({"yes", "no"}));
        cmd->callback([&ctx, sid, answer] {
            SessionId id;
            if (!parseSession(ctx, "sessions include", *sid, id)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "sessions include", store.error());
            const auto done = application::setIncludedInAnalysis(*store.value(), id, *answer == "yes");
            if (!done) return fail(ctx, "sessions include", done.error());
            ctx.exitCode = emitSuccess("sessions include", nlohmann::json{{"id", id}, {"included", *answer == "yes"}});
        });
    }
    {
        auto* cmd = ses->add_subcommand("explain", "Show one finding with its full evidence chain.");
        auto finding = std::make_shared<std::string>();
        cmd->add_option("finding", *finding, "Finding id (see `sessions findings`)")->required();
        cmd->callback([&ctx, finding] {
            auto store = openStore(ctx, OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, "sessions explain", store.error());
            auto result = analysis::DiagnosticService(*store.value()).explain(*finding);
            if (!result) return fail(ctx, "sessions explain", result.error());
            ctx.exitCode = emitSuccess("sessions explain", result.value());
        });
    }
    {
        auto* cmd = ses->add_subcommand("delete", "Delete a recorded session, its analysis and its owned files.");
        auto sid = std::make_shared<std::string>();
        auto yes = std::make_shared<bool>(false);
        cmd->add_option("id", *sid, "Session id")->required();
        cmd->add_flag("--yes", *yes, "Confirm the deletion (it cannot be undone)");
        cmd->callback([&ctx, sid, yes] {
            SessionId id;
            if (!parseSession(ctx, "sessions delete", *sid, id)) return;
            if (!*yes) return fail(ctx, "sessions delete", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "Deleting is permanent; repeat with --yes to confirm."));
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "sessions delete", store.error());
            auto removed = analysis::SessionService(*store.value()).remove(id);
            if (!removed) return fail(ctx, "sessions delete", removed.error());
            ctx.exitCode = emitSuccess("sessions delete", nlohmann::json{{"id", id}, {"filesRemoved", removed.value().filesRemoved}});
        });
    }
}

}  // namespace ludoris::cli
