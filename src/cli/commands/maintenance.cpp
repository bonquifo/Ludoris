#include "../commands.h"
#include "../store_access.h"
#include "../../storage/maintenance.h"
#include "../../storage/packed.h"

namespace ludoris::cli {

void registerMaintenance(CLI::App& app, CliContext& ctx) {
    auto* maint = app.add_subcommand("maintenance", "Inspect, clean and verify the local data store.");
    maint->require_subcommand(1);

    maint->add_subcommand("usage", "Show disk usage per data category.")->callback([&ctx] {
        auto store = openStore(ctx);
        if (!store) return fail(ctx, "maintenance usage", store.error());
        storage::MaintenanceService svc(*store.value());
        auto u = svc.usage();
        if (!u) return fail(ctx, "maintenance usage", u.error());
        ctx.exitCode = emitSuccess("maintenance usage", u.value());
    });

    {
        auto* cmd = maint->add_subcommand("purge", "Delete Ludoris-owned data (dry run unless --confirm).");
        auto scope = std::make_shared<std::string>();
        auto confirm = std::make_shared<bool>(false);
        cmd->add_option("scope", *scope, "cache | tmp | logs | staging | exports | sessions | everything")->required();
        cmd->add_flag("--confirm", *confirm, "Actually delete; without it only counts are reported");
        cmd->callback([&ctx, scope, confirm] {
            auto s = parseEnum<PurgeScope>(*scope);
            if (!s) return fail(ctx, "maintenance purge", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *scope + "' is not a purge scope."));
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "maintenance purge", store.error());
            storage::MaintenanceService svc(*store.value());
            auto r = svc.purge(*s, *confirm);
            if (!r) return fail(ctx, "maintenance purge", r.error());
            if (!*confirm) hint("Dry run: nothing was deleted. Re-run with --confirm to delete.");
            ctx.exitCode = emitSuccess("maintenance purge", r.value());
        });
    }
    maint->add_subcommand("compact", "Pack recordings made by earlier versions and give the freed space back. Nothing is removed.")
        ->callback([&ctx] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "maintenance compact", store.error());
            auto r = storage::packed::compact(*store.value(), ctx.stop);
            if (!r) return fail(ctx, "maintenance compact", r.error());
            ctx.exitCode = emitSuccess("maintenance compact", {{"rowsPacked", r.value().rowsPacked},
                                                               {"bytesBefore", r.value().bytesBefore},
                                                               {"bytesAfter", r.value().bytesAfter}});
        });
    maint->add_subcommand("check", "Verify database integrity, foreign keys and artifact checksums.")->callback([&ctx] {
        auto store = openStore(ctx);
        if (!store) return fail(ctx, "maintenance check", store.error());
        storage::MaintenanceService svc(*store.value());
        auto r = svc.checkIntegrity(ctx.stop);
        if (!r) return fail(ctx, "maintenance check", r.error());
        ctx.exitCode = emitSuccess("maintenance check", r.value());
    });
    {
        auto* cmd = maint->add_subcommand("recover", "Recover from an interrupted run: mark stale captures interrupted and find orphan files.");
        auto removeOrphans = std::make_shared<bool>(false);
        cmd->add_flag("--remove-orphans", *removeOrphans, "Delete orphaned staging/committed folders that no session refers to");
        cmd->callback([&ctx, removeOrphans] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "maintenance recover", store.error());
            storage::MaintenanceService svc(*store.value());
            auto r = svc.recoverOrphans(*removeOrphans);
            if (!r) return fail(ctx, "maintenance recover", r.error());
            ctx.exitCode = emitSuccess("maintenance recover", r.value());
        });
    }
}

}  // namespace ludoris::cli
