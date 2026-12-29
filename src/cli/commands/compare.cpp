// `compare`, `estimate`, `references`, `import`, `sessions export|retest-plan`: measured comparison, evidence-backed
// estimates and portable records. Everything is local; nothing is sent anywhere.
#include "../commands.h"
#include "../store_access.h"
#include "../../application/experiments.h"
#include "../../application/settings_capture.h"
#include "../../application/traits_explain.h"
#include "../../analysis/compare/comparison_service.h"
#include "../../analysis/predict/prediction_service.h"
#include "../../analysis/report/reference.h"
#include "../../analysis/report/report_service.h"
#include "../../platform/text.h"
#include "../../storage/preferences.h"
#include "../../storage/repositories.h"

#include <fstream>
#include <sstream>

namespace ludoris::cli {

namespace {

Error usage(const std::string& message, const std::string& detail = {}) {
    return makeError(ErrorCode::InvalidArgument, Subsystem::Cli, message, detail);
}

Result<SessionId> sessionId(const std::string& text) {
    auto id = SessionId::parse(text);
    if (!id) return usage("'" + text + "' is not a valid session id.");
    return *id;
}

// JSON given inline or as @file.
Result<nlohmann::json> jsonArgument(const std::string& value, const char* what) {
    std::string text = value;
    if (!text.empty() && text[0] == '@') {
        std::ifstream in(pathFromUtf8(text.substr(1)), std::ios::binary);
        if (!in) return makeError(ErrorCode::NotFound, Subsystem::Cli, std::string("The ") + what + " file could not be read.");
        std::stringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    }
    auto j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return usage(std::string("The ") + what + " is not a valid JSON object.");
    return j;
}

storage::RedactionContext redaction(storage::Store& store, bool includePaths) {
    bool include = includePaths;
    storage::PreferenceService prefs(store);
    if (auto p = prefs.get("privacy.include_paths_in_exports"); p && p.value().value.is_boolean()) include = include || p.value().value.get<bool>();
    return storage::RedactionContext::fromEnvironment(include);
}

nlohmann::json filesJson(const analysis::ExportResult& r) {
    nlohmann::json files = nlohmann::json::array();
    for (const auto& f : r.files) files.push_back(pathToUtf8(f));
    return files;
}

struct ExportArgs {
    std::string out, format = "json";
    bool includePaths = false;
};

void addExportOptions(CLI::App* cmd, const std::shared_ptr<ExportArgs>& a, bool required) {
    auto* out = cmd->add_option("--out", a->out, "Write the result to this new file");
    auto* format = cmd->add_option("--format", a->format, "json | csv | html");
    cmd->add_flag("--include-paths", a->includePaths, "Keep file paths in the export (off by default)");
    if (required) {
        out->required();
        format->required();
    }
}

// Opens the store, runs `body` and prints its result.
template <class Body>
void run(CliContext& ctx, const std::string& command, Body body) {
    auto store = openStore(ctx);
    if (!store) return fail(ctx, command, store.error());
    Result<nlohmann::json> result = body(*store.value());
    if (!result) return fail(ctx, command, result.error());
    ctx.exitCode = emitSuccess(command, result.value());
}

Result<nlohmann::json> maybeExport(storage::Store& store, nlohmann::json document, const std::string& kind, const ExportArgs& a) {
    if (a.out.empty()) return document;
    LUDORIS_TRY(format, analysis::parseExportFormat(a.format));
    analysis::ReportService reports(store, redaction(store, a.includePaths));
    LUDORIS_TRY(written, reports.exportDocument(document, kind, format.value(), pathFromUtf8(a.out)));
    document["exportedFiles"] = filesJson(written.value());
    return document;
}

}  // namespace

void registerCompare(CLI::App& app, CliContext& ctx) {
    // ---- compare ----
    {
        auto* cmd = app.add_subcommand("compare", "Compare two recorded sessions of the same game.");
        auto baseline = std::make_shared<std::string>();
        auto candidate = std::make_shared<std::string>();
        auto out = std::make_shared<ExportArgs>();
        cmd->add_option("--baseline", *baseline, "Session id to compare against")->required();
        cmd->add_option("--candidate", *candidate, "Session id being compared")->required();
        addExportOptions(cmd, out, false);
        cmd->callback([&ctx, baseline, candidate, out] {
            run(ctx, "compare", [&](storage::Store& store) -> Result<nlohmann::json> {
                LUDORIS_TRY(a, sessionId(*baseline));
                LUDORIS_TRY(b, sessionId(*candidate));
                LUDORIS_TRY(result, analysis::ComparisonService(store).compare(a.value(), b.value()));
                LUDORIS_TRY(changes, application::sessionSettingChanges(store, a.value(), b.value()));
                result.value()["settingChanges"] = changes.value();
                return maybeExport(store, result.value(), "comparison", *out);
            });
        });
    }

    // ---- guided experiments ----
    {
        auto* cmd = app.add_subcommand("experiments", "Find out one thing: record, change one setting yourself, record again.");
        cmd->require_subcommand(1);
        const auto gameArgument = [](const std::string& text) -> Result<GameId> {
            const auto id = GameId::parse(text);
            if (!id) return usage("'" + text + "' is not a valid game id.");
            return *id;
        };
        {
            auto* sub = cmd->add_subcommand("kinds", "The questions that can be asked.");
            sub->callback([&ctx] {
                nlohmann::json out = nlohmann::json::array();
                for (const auto& t : application::experimentTemplates())
                    out.push_back({{"kind", t.id}, {"question", t.question}, {"change", t.change}, {"keepSame", t.keepSame},
                                   {"oneRecording", t.oneRecording}});
                ctx.exitCode = emitSuccess("experiments kinds", out);
            });
        }
        {
            auto* sub = cmd->add_subcommand("list", "The experiments of a game.");
            auto game = std::make_shared<std::string>();
            sub->add_option("game", *game)->required();
            sub->callback([&ctx, game, gameArgument] {
                run(ctx, "experiments list", [&](storage::Store& store) -> Result<nlohmann::json> {
                    LUDORIS_TRY(id, gameArgument(*game));
                    LUDORIS_TRY(views, application::experimentsFor(store, id.value()));
                    nlohmann::json out = nlohmann::json::array();
                    for (const auto& v : views.value()) out.push_back(application::experimentJson(v));
                    return out;
                });
            });
        }
        {
            auto* sub = cmd->add_subcommand("start", "Start with the first recording.");
            auto game = std::make_shared<std::string>();
            auto kind = std::make_shared<std::string>();
            auto first = std::make_shared<std::string>();
            sub->add_option("game", *game)->required();
            sub->add_option("kind", *kind)->required();
            sub->add_option("--first", *first, "The recording made before the change")->required();
            sub->callback([&ctx, game, kind, first, gameArgument] {
                run(ctx, "experiments start", [&](storage::Store& store) -> Result<nlohmann::json> {
                    LUDORIS_TRY(id, gameArgument(*game));
                    LUDORIS_TRY(session, sessionId(*first));
                    LUDORIS_TRY(created, application::startExperiment(store, id.value(), *kind, session.value()));
                    return nlohmann::json{{"id", created.value()}};
                });
            });
        }
        {
            auto* sub = cmd->add_subcommand("finish", "Compare the second recording with the first.");
            auto id = std::make_shared<std::string>();
            auto second = std::make_shared<std::string>();
            sub->add_option("id", *id)->required();
            sub->add_option("--second", *second, "The recording made after the change (not needed for one-recording kinds)");
            sub->callback([&ctx, id, second] {
                run(ctx, "experiments finish", [&](storage::Store& store) -> Result<nlohmann::json> {
                    SessionId candidate;
                    if (!second->empty()) {
                        LUDORIS_TRY(parsed, sessionId(*second));
                        candidate = parsed.value();
                    }
                    LUDORIS_TRY(view, application::finishExperiment(store, *id, candidate));
                    return application::experimentJson(view.value());
                });
            });
        }
        {
            auto* sub = cmd->add_subcommand("remove", "Forget an experiment (its recordings stay).");
            auto id = std::make_shared<std::string>();
            sub->add_option("id", *id)->required();
            sub->callback([&ctx, id] {
                run(ctx, "experiments remove", [&](storage::Store& store) -> Result<nlohmann::json> {
                    LUDORIS_CHECK(application::removeExperiment(store, *id));
                    return nlohmann::json{{"removed", *id}};
                });
            });
        }
    }

    // ---- estimate ----
    {
        auto* cmd = app.add_subcommand("estimate", "Answer a what-if from measured runs, or say which evidence is missing.");
        auto config = std::make_shared<std::string>();
        auto conditions = std::make_shared<std::string>();
        auto targetFps = std::make_shared<double>(0.0);
        auto out = std::make_shared<ExportArgs>();
        cmd->add_option("--config", *config, "Requested setup as JSON or @file: {\"game\": id, \"baselineSession\"?, \"hardware\"?, \"method\"?}");
        cmd->add_option("--conditions", *conditions, "Target test conditions as JSON or @file");
        cmd->add_option("--target-fps", *targetFps, "Frame rate you would like to reach");
        addExportOptions(cmd, out, false);
        cmd->callback([&ctx, cmd, config, conditions, targetFps, out] {
            if (!cmd->get_subcommands().empty()) return;
            run(ctx, "estimate", [&](storage::Store& store) -> Result<nlohmann::json> {
                if (config->empty() || conditions->empty()) return usage("Both --config and --conditions are required.");
                LUDORIS_TRY(request, jsonArgument(*config, "configuration"));
                LUDORIS_TRY(document, jsonArgument(*conditions, "conditions"));
                TestConditions parsed;
                try {
                    parsed = document.value().get<TestConditions>();
                } catch (const std::exception& e) {
                    return usage("The conditions do not match the schema.", e.what());
                }
                std::optional<double> target;
                if (*targetFps != 0.0) {
                    if (!(*targetFps > 0 && *targetFps <= 1000)) return usage("--target-fps must be between 0 and 1000.");
                    target = *targetFps;
                }
                LUDORIS_TRY(result, analysis::predict::PredictionService(store).estimate(request.value(), parsed, target));
                return maybeExport(store, result.value(), "estimate", *out);
            });
        });
        for (const char* name : {"show", "reproduce"}) {
            const bool reproduce = std::string(name) == "reproduce";
            auto* sub = cmd->add_subcommand(name, reproduce ? "Recompute a stored estimate from its source runs and compare."
                                                            : "Show a stored estimate.");
            auto id = std::make_shared<std::string>();
            sub->add_option("id", *id, "Estimate id")->required();
            sub->callback([&ctx, id, reproduce] {
                run(ctx, reproduce ? "estimate reproduce" : "estimate show", [&](storage::Store& store) {
                    analysis::predict::PredictionService service(store);
                    return reproduce ? service.reproduce(*id) : service.get(*id);
                });
            });
        }
    }

    // ---- references ----
    {
        auto* refs = app.add_subcommand("references", "Runs that can serve as references, and portable reference records.");
        refs->require_subcommand(1);
        auto* list = refs->add_subcommand("list", "List references for a session, or all finished runs of a game.");
        auto target = std::make_shared<std::string>();
        auto game = std::make_shared<std::string>();
        list->add_option("--target", *target, "Session to find comparable runs for");
        list->add_option("--game", *game, "Game id");
        list->callback([&ctx, target, game] {
            run(ctx, "references list", [&](storage::Store& store) -> Result<nlohmann::json> {
                if (target->empty() == game->empty()) return usage("Give either --target <session> or --game <id>.");
                if (!target->empty()) {
                    LUDORIS_TRY(id, sessionId(*target));
                    return analysis::ComparisonService(store).listEligibleReferences(id.value());
                }
                const auto gid = GameId::parse(*game);
                if (!gid) return usage("'" + *game + "' is not a valid game id.");
                auto g = store.lock();
                LUDORIS_TRY(runs, analysis::loadGameRuns(g.db(), *gid));
                nlohmann::json items = nlohmann::json::array();
                for (const auto& r : runs.value().runs)
                    items.push_back({{"sessionId", r.sessionId}, {"origin", r.imported ? "imported" : "local"}, {"startUtc", r.startUtc},
                                     {"labels", r.labels}, {"fields", r.fields}});
                return nlohmann::json{{"items", items}, {"notAnalyzed", runs.value().notAnalyzed}};
            });
        });
        auto* exp = refs->add_subcommand("export", "Write one session as a redacted ludoris.reference/1.0 record.");
        auto id = std::make_shared<std::string>();
        auto out = std::make_shared<std::string>();
        auto includePaths = std::make_shared<bool>(false);
        exp->add_option("id", *id, "Session id")->required();
        exp->add_option("--out", *out, "New file to write")->required();
        exp->add_flag("--include-paths", *includePaths, "Keep file paths in the export (off by default)");
        exp->callback([&ctx, id, out, includePaths] {
            run(ctx, "references export", [&](storage::Store& store) -> Result<nlohmann::json> {
                LUDORIS_TRY(sid, sessionId(*id));
                LUDORIS_TRY(record, analysis::buildReference(store, sid.value(), redaction(store, *includePaths)));
                // Written through the report writer so the same file rules apply; the record itself stays the document.
                analysis::ReportService reports(store, redaction(store, *includePaths));
                LUDORIS_TRY(written, reports.writeRecord(record.value(), pathFromUtf8(*out)));
                return nlohmann::json{{"sessionId", sid.value()}, {"files", filesJson(written.value())}};
            });
        });
    }

    // ---- import ----
    {
        auto* cmd = app.add_subcommand("import", "Import a reference record or a session report (stored as imported, unverified).");
        auto file = std::make_shared<std::string>();
        auto game = std::make_shared<std::string>();
        cmd->add_option("--file", *file, "The JSON file to import")->required();
        cmd->add_option("--game", *game, "Attach to this game instead of matching by build");
        cmd->callback([&ctx, file, game] {
            run(ctx, "import", [&](storage::Store& store) -> Result<nlohmann::json> {
                std::optional<GameId> forced;
                if (!game->empty()) {
                    forced = GameId::parse(*game);
                    if (!forced) return usage("'" + *game + "' is not a valid game id.");
                }
                LUDORIS_TRY(result, analysis::importReference(store, pathFromUtf8(*file), forced));
                return nlohmann::json(result.value());
            });
        });
    }

    // ---- sessions export | retest-plan ----
    auto* ses = app.get_subcommand("sessions");
    {
        auto* cmd = ses->add_subcommand("export", "Export a session report (JSON, CSV or HTML), redacted by default.");
        auto id = std::make_shared<std::string>();
        auto out = std::make_shared<ExportArgs>();
        cmd->add_option("id", *id, "Session id")->required();
        addExportOptions(cmd, out, true);
        cmd->callback([&ctx, id, out] {
            run(ctx, "sessions export", [&](storage::Store& store) -> Result<nlohmann::json> {
                LUDORIS_TRY(sid, sessionId(*id));
                LUDORIS_TRY(format, analysis::parseExportFormat(out->format));
                analysis::ReportService reports(store, redaction(store, out->includePaths));
                if (auto observed = application::sessionTraits(store, sid.value()))
                    reports.attach("howItWorks", application::traitItemsJson(observed.value()));
                LUDORIS_TRY(written, reports.exportSession(sid.value(), format.value(), pathFromUtf8(out->out)));
                return nlohmann::json{{"sessionId", sid.value()}, {"format", out->format}, {"files", filesJson(written.value())}};
            });
        });
    }
    {
        auto* cmd = ses->add_subcommand("retest-plan", "What to keep the same and what to change for a meaningful retest.");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id, "Session id")->required();
        cmd->callback([&ctx, id] {
            run(ctx, "sessions retest-plan", [&](storage::Store& store) -> Result<nlohmann::json> {
                LUDORIS_TRY(sid, sessionId(*id));
                return analysis::ComparisonService(store).retestPlan(sid.value());
            });
        });
    }
}

}  // namespace ludoris::cli
