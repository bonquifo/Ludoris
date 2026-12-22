#include "../commands.h"
#include "../store_access.h"
#include "../../inspection/ghidra_adapter.h"
#include "../../inspection/inspection_service.h"
#include "../../storage/preferences.h"

#include <iostream>

namespace ludoris::cli {

namespace {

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

void registerInspect(CLI::App& app, CliContext& ctx) {
    // ---- inspect ----
    auto* cmd = app.add_subcommand("inspect", "Statically inspect a game's program file and folder (read-only; the game is never started).");
    auto game = std::make_shared<std::string>();
    auto path = std::make_shared<std::string>();
    auto noHash = std::make_shared<bool>(false);
    auto noScan = std::make_shared<bool>(false);
    auto deep = std::make_shared<bool>(false);
    auto authorized = std::make_shared<bool>(false);
    cmd->add_option("--game", *game, "Game id (see `games list`)")->required();
    cmd->add_option("--path", *path, "Program to inspect when the game's path was not saved");
    cmd->add_flag("--no-hash", *noHash, "Skip the SHA-256 of the program (builds are then matched by size and time)");
    cmd->add_flag("--no-folder-scan", *noScan, "Do not enumerate the install folder");
    cmd->add_flag("--deep", *deep, "Also run the optional offline deep analysis (requires --confirm-authorized)");
    cmd->add_flag("--confirm-authorized", *authorized, "Confirm you are authorized to analyze this build in depth");
    cmd->callback([&ctx, game, path, noHash, noScan, deep, authorized] {
        GameId id;
        if (!parseGameId(ctx, "inspect", *game, id)) return;
        auto store = openStore(ctx);
        if (!store) return fail(ctx, "inspect", store.error());
        std::unique_ptr<inspection::GhidraAnalyzer> analyzer;
        if (*deep) {
            inspection::GhidraOptions g;
            storage::PreferenceService prefs(*store.value());
            if (auto p = prefs.get("deep.ghidra_path"); p && p.value().value.is_string())
                g.ghidraHome = pathFromUtf8(p.value().value.get<std::string>());
            analyzer = std::make_unique<inspection::GhidraAnalyzer>(store.value()->root(), g);
        }
        inspection::InspectionService svc(*store.value(), analyzer.get());
        inspection::InspectOptions o;
        o.hash = !*noHash;
        o.folderScan = !*noScan;
        o.deep = *deep;
        o.confirmAuthorized = *authorized;
        if (!path->empty()) o.pathOverride = pathFromUtf8(*path);
        if (o.hash) {
            auto last = std::make_shared<int>(-1);
            o.onHashProgress = [last](std::uint64_t done, std::uint64_t total) {
                if (total < 256ull * 1024 * 1024) return;   // only worth reporting for large files
                const int pct = static_cast<int>(done * 100 / total);
                if (pct / 10 != *last / 10) {
                    *last = pct;
                    std::cerr << "hashing: " << pct << "%\n";
                }
            };
        }
        auto r = svc.inspect(id, o, ctx.stop);
        if (!r) return fail(ctx, "inspect", r.error());
        if (r.value().record.status == InspectionStatus::Failed)
            hint("The program could not be read as a Windows executable; see facts.pe for the reason.");
        ctx.exitCode = emitSuccess("inspect", r.value());
    });

    // ---- games evidence ----
    auto* games = app.get_subcommand("games");
    auto* ev = games->add_subcommand("evidence", "Show the stored static evidence for a game's latest inspection.");
    auto evGame = std::make_shared<std::string>();
    auto area = std::make_shared<std::string>();
    ev->add_option("game", *evGame, "Game id")->required();
    ev->add_option("--subsystem", *area, "Only this area (e.g. graphics_api, engine, upscaler)");
    ev->callback([&ctx, evGame, area] {
        GameId id;
        if (!parseGameId(ctx, "games evidence", *evGame, id)) return;
        inspection::EvidenceFilter filter;
        if (!area->empty()) {
            auto a = parseEnum<EvidenceArea>(*area);
            if (!a) return fail(ctx, "games evidence", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *area + "' is not a known subsystem."));
            filter.area = *a;
        }
        auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting);
        if (!store) return fail(ctx, "games evidence", store.error());
        inspection::InspectionService svc(*store.value());
        auto latest = svc.latest(id);
        if (!latest) return fail(ctx, "games evidence", latest.error());
        if (!latest.value())
            return fail(ctx, "games evidence", makeError(ErrorCode::NotFound, Subsystem::Cli, "This game has not been inspected yet.", {}, false, "Run `inspect --game <id>` first."));
        auto evidence = svc.evidence(latest.value()->record.id, filter);
        if (!evidence) return fail(ctx, "games evidence", evidence.error());
        ctx.exitCode = emitSuccess("games evidence", nlohmann::json{{"inspection", latest.value()->record},
                                                                    {"build", latest.value()->build},
                                                                    {"evidence", evidence.value()}});
    });
}

}  // namespace ludoris::cli
