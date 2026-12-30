#include "../commands.h"
#include "../store_access.h"
#include "../../application/engine_section.h"
#include "../../application/game_analysis.h"
#include "../../application/game_identity.h"
#include "../../application/protection_policy.h"
#include "../../application/settings_capture.h"
#include "../../application/traits_explain.h"
#include "../../platform/system_listings.h"
#include "../../platform/text.h"
#include "../../storage/profile_service.h"

namespace ludoris::cli {

namespace {

template <class T>
bool parseEnumOption(CliContext& ctx, const std::string& command, const std::string& text, const char* what, T& out) {
    auto e = parseEnum<T>(text);
    if (!e) {
        fail(ctx, command, makeError(ErrorCode::InvalidArgument, Subsystem::Cli, std::string("'") + text + "' is not a valid " + what + "."));
        return false;
    }
    out = *e;
    return true;
}

bool parseGameId(CliContext& ctx, const std::string& command, const std::string& text, GameId& out) {
    auto id = GameId::parse(text);
    if (!id) {
        fail(ctx, command, makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + text + "' is not a valid game id."));
        return false;
    }
    out = *id;
    return true;
}

}  // namespace

void registerGames(CLI::App& app, CliContext& ctx) {
    auto* games = app.add_subcommand("games", "Manage the game profiles in your library (game folders are only ever read).");
    games->require_subcommand(1);

    // ---- add ----
    {
        auto* cmd = games->add_subcommand("add", "Add a game by its program (.exe) or by a folder that contains it.");
        auto path = std::make_shared<std::string>();
        auto title = std::make_shared<std::string>();
        auto exe = std::make_shared<std::string>();
        auto consent = std::make_shared<bool>(false);
        cmd->add_option("path", *path, "Program (.exe) or game folder")->required();
        cmd->add_option("--title", *title, "Display name (default: file or folder name)");
        cmd->add_option("--exe", *exe, "Program inside the folder to use when several candidates exist");
        cmd->add_flag("--consent-save-path", *consent, "Allow Ludoris to remember the file path (otherwise only a file fingerprint is stored)");
        cmd->callback([&ctx, path, title, exe, consent] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games add", store.error());
            storage::ProfileService svc(*store.value());
            storage::AddGameRequest req;
            req.path = pathFromUtf8(*path);
            req.title = *title;
            req.consentToSavePath = *consent;
            if (!exe->empty()) req.exe = pathFromUtf8(*exe);
            auto r = svc.add(req, ctx.stop);
            if (!r) return fail(ctx, "games add", r.error());
            if (r.value().profile) {   // the official title and launcher, when a launcher's list names them
                const auto id = r.value().profile->id;
                (void)application::identifyProfile(*store.value(), id, application::systemIdentitySources(),
                                                   req.exe ? *req.exe : req.path);
                if (const auto updated = svc.get(id)) r.value().profile = updated.value().profile;
            }
            if (r.value().needsSelection) hint("Several programs were found. Re-run with --exe <path> to choose one; flagged entries are probably not the game.");
            ctx.exitCode = emitSuccess("games add", r.value());
        });
    }
    // ---- list ----
    {
        auto* cmd = games->add_subcommand("list", "List games (paged).");
        auto search = std::make_shared<std::string>();
        auto sort = std::make_shared<std::string>("recent_activity");
        auto filter = std::make_shared<std::string>("all");
        auto pageSize = std::make_shared<int>(50);
        auto cursor = std::make_shared<std::string>();
        cmd->add_option("--search", *search, "Filter by name");
        cmd->add_option("--sort", *sort, "recent_activity | name | avg_fps | one_pct_low | last_capture");
        cmd->add_option("--filter", *filter, "all | with_reports | inspected | added_only | missing");
        cmd->add_option("--page-size", *pageSize, "Items per page (1-200)");
        cmd->add_option("--cursor", *cursor, "Cursor from a previous page");
        cmd->callback([&ctx, search, sort, filter, pageSize, cursor] {
            storage::GameListQuery q;
            q.search = *search;
            q.pageSize = *pageSize;
            if (!parseEnumOption(ctx, "games list", *sort, "sort", q.sort)) return;
            if (!parseEnumOption(ctx, "games list", *filter, "filter", q.filter)) return;
            if (!cursor->empty()) q.cursor = *cursor;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games list", store.error());
            storage::ProfileService svc(*store.value());
            auto page = svc.list(q);
            if (!page) return fail(ctx, "games list", page.error());
            nlohmann::json items = nlohmann::json::array();
            for (const auto& it : page.value().items) {
                nlohmann::json j = {{"profile", it.profile}, {"reportCount", it.reportCount}, {"inspected", it.inspected}};
                j["lastCaptureUtc"] = it.lastCaptureUtc ? nlohmann::json(it.lastCaptureUtc->value) : nlohmann::json(nullptr);
                j["avgFps"] = it.avgFps ? nlohmann::json(*it.avgFps) : nlohmann::json(nullptr);
                j["onePercentLowFps"] = it.onePctLowFps ? nlohmann::json(*it.onePctLowFps) : nlohmann::json(nullptr);
                items.push_back(std::move(j));
            }
            nlohmann::json data = {{"items", items}, {"nextCursor", page.value().nextCursor ? nlohmann::json(*page.value().nextCursor) : nlohmann::json(nullptr)}};
            ctx.exitCode = emitSuccess("games list", data);
        });
    }
    // ---- info ----
    {
        auto* cmd = games->add_subcommand("info", "Show one game profile.");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->callback([&ctx, id] {
            GameId gid;
            if (!parseGameId(ctx, "games info", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games info", store.error());
            storage::ProfileService svc(*store.value());
            auto d = svc.get(gid);
            if (!d) return fail(ctx, "games info", d.error());
            nlohmann::json data = d.value();
            const auto& p = d.value().profile;
            data["launcherText"] = inspection::launcherLabel(p.launcher.value_or(""));
            data["identification"] = nullptr;
            if (p.selectedPath) {
                const auto sources = application::systemIdentitySources();
                const auto m = inspection::identifyGame(pathFromUtf8(*p.selectedPath), sources.launchers());
                data["identification"] = {{"launcher", m.launcher}, {"title", m.title}, {"titleSource", toString(m.titleSource)},
                                          {"appId", m.appId}, {"evidence", m.evidence}};
            }
            ctx.exitCode = emitSuccess("games info", data);
        });
    }
    // ---- settings ----
    {
        auto* cmd = games->add_subcommand("settings", "Show what the game's, Windows' and the driver's settings say now (read-only).");
        auto id = std::make_shared<std::string>();
        auto file = std::make_shared<std::string>();
        auto forget = std::make_shared<bool>(false);
        cmd->add_option("id", *id)->required();
        cmd->add_option("--file", *file, "Also read this settings file of the game, and remember it");
        cmd->add_flag("--forget-file", *forget, "Stop reading the settings file chosen earlier");
        cmd->callback([&ctx, id, file, forget] {
            GameId gid;
            if (!parseGameId(ctx, "games settings", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games settings", store.error());
            if (*forget || !file->empty()) {
                std::optional<std::filesystem::path> chosen;
                if (!*forget) chosen = std::filesystem::absolute(pathFromUtf8(*file));
                const auto saved = application::chooseSettingsFile(*store.value(), gid, chosen);
                if (!saved) return fail(ctx, "games settings", saved.error());
            }
            const auto view = application::gameSettingsNow(*store.value(), gid);
            if (!view) return fail(ctx, "games settings", view.error());
            ctx.exitCode = emitSuccess("games settings", view.value());
        });
    }
    // ---- traits ----
    {
        auto* cmd = games->add_subcommand("traits", "What inspection and recordings show about how the game works.");
        auto id = std::make_shared<std::string>();
        auto build = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->add_option("--build", *build, "Use the recordings of this build instead of the newest");
        cmd->callback([&ctx, id, build] {
            GameId gid;
            if (!parseGameId(ctx, "games traits", *id, gid)) return;
            std::optional<BuildId> wanted;
            if (!build->empty()) {
                wanted = BuildId::parse(*build);
                if (!wanted)
                    return fail(ctx, "games traits", makeError(ErrorCode::InvalidArgument, Subsystem::Cli,
                                                               "'" + *build + "' is not a valid build id."));
            }
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games traits", store.error());
            const auto view = application::howItWorks(*store.value(), gid, wanted);
            if (!view) return fail(ctx, "games traits", view.error());
            ctx.exitCode = emitSuccess("games traits", application::howItWorksJson(view.value()));
        });
    }
    // ---- analysis and flow over all recordings ----
    for (const bool flow : {false, true}) {
        auto* cmd = games->add_subcommand(flow ? "flow" : "analysis",
                                          flow ? "Show how work moved through the PC over all of a game's recordings."
                                               : "Show what all of a game's recordings say: verdict, numbers, strengths and weaknesses.");
        auto id = std::make_shared<std::string>();
        auto setup = std::make_shared<std::string>("current");
        cmd->add_option("id", *id)->required();
        cmd->add_option("--setup", *setup, "current (default), all, or the number of a setup from the analysis");
        cmd->callback([&ctx, id, setup, flow] {
            const std::string command = flow ? "games flow" : "games analysis";
            GameId gid;
            if (!parseGameId(ctx, command, *id, gid)) return;
            analysis::game::SetupChoice choice;
            if (*setup == "all") choice.kind = analysis::game::SetupChoice::Kind::All;
            else if (*setup != "current") {
                if (setup->empty() || setup->size() > 4 || setup->find_first_not_of("0123456789") != std::string::npos)
                    return fail(ctx, command, makeError(ErrorCode::InvalidArgument, Subsystem::Cli,
                                                        "'" + *setup + "' is not current, all or the number of a setup."));
                choice = {analysis::game::SetupChoice::Kind::Index, std::stoi(*setup)};
            }
            // Writing is needed for recordings that have not been analysed yet.
            auto store = openStore(ctx);
            if (!store) return fail(ctx, command, store.error());
            if (flow) {
                const auto view = application::loadGameFlow(*store.value(), gid, application::systemNow(), choice);
                if (!view) return fail(ctx, command, view.error());
                ctx.exitCode = emitSuccess(command, nlohmann::json(view.value()));
            } else {
                const auto view = application::loadGameAnalysis(*store.value(), gid, application::systemNow(), choice);
                if (!view) return fail(ctx, command, view.error());
                ctx.exitCode = emitSuccess(command, nlohmann::json(view.value()));
            }
        });
    }
    // ---- what is known about the game's engine ----
    {
        auto* cmd = games->add_subcommand("engine", "Show what a Unity or Unreal game's files and log say about how it works.");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->callback([&ctx, id] {
            GameId gid;
            if (!parseGameId(ctx, "games engine", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games engine", store.error());
            const auto section = application::engineSection(*store.value(), gid);
            if (!section) return fail(ctx, "games engine", section.error());
            ctx.exitCode = emitSuccess("games engine", nlohmann::json(section.value()));
        });
    }
    // ---- identify ----
    {
        auto* cmd = games->add_subcommand("identify", "Find the game's official title and launcher again (read-only).");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->callback([&ctx, id] {
            GameId gid;
            if (!parseGameId(ctx, "games identify", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games identify", store.error());
            auto r = application::identifyProfile(*store.value(), gid, application::systemIdentitySources());
            if (!r) return fail(ctx, "games identify", r.error());
            const auto& m = r.value().match;
            ctx.exitCode = emitSuccess("games identify",
                                       nlohmann::json{{"launcher", m.launcher}, {"launcherText", inspection::launcherLabel(m.launcher)},
                                                      {"title", m.title}, {"titleSource", toString(m.titleSource)}, {"appId", m.appId},
                                                      {"evidence", m.evidence}, {"titleChanged", r.value().titleChanged},
                                                      {"artworkChanged", r.value().artworkChanged}});
        });
    }
    // ---- protection ----
    {
        auto* cmd = games->add_subcommand("protection", "Show the anti-cheat found for a game and what careful mode turns off.");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->callback([&ctx, id] {
            GameId gid;
            if (!parseGameId(ctx, "games protection", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games protection", store.error());
            {
                auto g = store.value()->lock();
                if (auto row = storage::games::get(g.db(), gid); !row) return fail(ctx, "games protection", row.error());
            }
            const auto state = application::protectionState(*store.value(), gid);
            const auto plan = application::planProtection(state);
            nlohmann::json products = nlohmann::json::array();
            for (const auto& p : state.products)
                products.push_back({{"id", p.id}, {"label", p.label}, {"inGameFolder", p.inGameFolder}, {"startedGame", p.startedGame}});
            // What is installed on this PC, whichever game it came with. Names from the service list only.
            nlohmann::json services = nlohmann::json::array();
            for (const auto& s : inspection::antiCheatServices(inspection::embeddedAntiCheatCatalog(), windowsListings()->services()))
                services.push_back({{"product", s.productId}, {"service", s.service}, {"running", s.running}});
            ctx.exitCode = emitSuccess("games protection",
                                       nlohmann::json{{"state", application::protectionStatusName(state.status)},
                                                      {"unknownReason", state.unknownReason}, {"products", products},
                                                      {"plan", {{"careful", plan.careful}, {"openThreads", plan.openThreads},
                                                                {"readout", plan.readout}, {"reason", plan.reason}}},
                                                      {"text", application::protectionText(plan)},
                                                      {"servicesOnThisPc", services}});
        });
    }
    // ---- set-launcher ----
    {
        auto* cmd = games->add_subcommand("set-launcher", "Set the launcher shown for a game: an id, none, or auto to detect it.");
        auto id = std::make_shared<std::string>();
        auto choice = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->add_option("launcher", *choice)->required();
        cmd->callback([&ctx, id, choice] {
            GameId gid;
            if (!parseGameId(ctx, "games set-launcher", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games set-launcher", store.error());
            auto done = application::setLauncher(*store.value(), gid, *choice, application::systemIdentitySources());
            if (!done) return fail(ctx, "games set-launcher", done.error());
            storage::ProfileService svc(*store.value());
            auto d = svc.get(gid);
            if (!d) return fail(ctx, "games set-launcher", d.error());
            ctx.exitCode = emitSuccess("games set-launcher", d.value().profile);
        });
    }
    // ---- rename ----
    {
        auto* cmd = games->add_subcommand("rename", "Rename a game profile.");
        auto id = std::make_shared<std::string>();
        auto name = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->add_option("name", *name)->required();
        cmd->callback([&ctx, id, name] {
            GameId gid;
            if (!parseGameId(ctx, "games rename", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games rename", store.error());
            storage::ProfileService svc(*store.value());
            auto p = svc.rename(gid, *name);
            if (!p) return fail(ctx, "games rename", p.error());
            ctx.exitCode = emitSuccess("games rename", p.value());
        });
    }
    // ---- relocate ----
    {
        auto* cmd = games->add_subcommand("relocate", "Point a game profile at a moved or reinstalled program.");
        auto id = std::make_shared<std::string>();
        auto path = std::make_shared<std::string>();
        auto consent = std::make_shared<bool>(false);
        cmd->add_option("id", *id)->required();
        cmd->add_option("path", *path)->required();
        cmd->add_flag("--consent-save-path", *consent, "Allow Ludoris to remember the new path");
        cmd->callback([&ctx, id, path, consent] {
            GameId gid;
            if (!parseGameId(ctx, "games relocate", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games relocate", store.error());
            storage::ProfileService svc(*store.value());
            auto r = svc.relocate(gid, pathFromUtf8(*path), *consent, ctx.stop);
            if (!r) return fail(ctx, "games relocate", r.error());
            (void)application::identifyProfile(*store.value(), gid, application::systemIdentitySources(), pathFromUtf8(*path));
            if (const auto updated = svc.get(gid)) r.value().profile = updated.value().profile;
            if (r.value().buildChanged) hint("The program differs from the build that was inspected earlier (build_changed). Re-inspect before comparing results.");
            ctx.exitCode = emitSuccess("games relocate", r.value());
        });
    }
    // ---- remove ----
    {
        auto* cmd = games->add_subcommand("remove", "Remove a game profile (never touches the game's files).");
        auto id = std::make_shared<std::string>();
        auto retention = std::make_shared<std::string>("keep_reports");
        auto confirm = std::make_shared<bool>(false);
        cmd->add_option("id", *id)->required();
        cmd->add_option("--retention", *retention, "keep_reports (archive the profile, keep its reports) | delete_all (delete profile, reports and captured data)");
        cmd->add_flag("--confirm", *confirm, "Required for delete_all");
        cmd->callback([&ctx, id, retention, confirm] {
            GameId gid;
            if (!parseGameId(ctx, "games remove", *id, gid)) return;
            Retention ret;
            if (!parseEnumOption(ctx, "games remove", *retention, "retention", ret)) return;
            if (ret == Retention::DeleteAll && !*confirm)
                return fail(ctx, "games remove", makeError(ErrorCode::InvalidArgument, Subsystem::Cli,
                                                           "delete_all permanently deletes this game's reports and captured data.", {}, false,
                                                           "Re-run with --confirm to proceed."));
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games remove", store.error());
            storage::ProfileService svc(*store.value());
            auto r = svc.remove(gid, ret);
            if (!r) return fail(ctx, "games remove", r.error());
            ctx.exitCode = emitSuccess("games remove", r.value());
        });
    }
    // ---- set-art ----
    {
        auto* cmd = games->add_subcommand("set-art", "Use a PNG or JPEG (10 MiB max) as the game's artwork.");
        auto id = std::make_shared<std::string>();
        auto image = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->add_option("image", *image)->required();
        cmd->callback([&ctx, id, image] {
            GameId gid;
            if (!parseGameId(ctx, "games set-art", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games set-art", store.error());
            storage::ProfileService svc(*store.value());
            auto p = svc.setArtwork(gid, pathFromUtf8(*image));
            if (!p) return fail(ctx, "games set-art", p.error());
            ctx.exitCode = emitSuccess("games set-art", p.value());
        });
    }
    // ---- validate ----
    {
        auto* cmd = games->add_subcommand("validate", "Check whether the saved program file is still present and unchanged.");
        auto id = std::make_shared<std::string>();
        cmd->add_option("id", *id)->required();
        cmd->callback([&ctx, id] {
            GameId gid;
            if (!parseGameId(ctx, "games validate", *id, gid)) return;
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "games validate", store.error());
            storage::ProfileService svc(*store.value());
            auto v = svc.validate(gid);
            if (!v) return fail(ctx, "games validate", v.error());
            ctx.exitCode = emitSuccess("games validate", v.value());
        });
    }
}

}  // namespace ludoris::cli
