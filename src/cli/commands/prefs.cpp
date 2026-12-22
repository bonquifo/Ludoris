#include "../commands.h"
#include "../store_access.h"
#include "../../storage/preferences.h"

namespace ludoris::cli {

namespace {
nlohmann::json entryJson(const storage::PrefEntry& e) {
    return nlohmann::json{{"key", e.key},
                          {"group", e.group},
                          {"value", e.value},
                          {"default", e.defaultValue},
                          {"isDefault", e.isDefault},
                          {"updatedUtc", e.updatedUtc ? nlohmann::json(e.updatedUtc->value) : nlohmann::json(nullptr)},
                          {"description", e.description},
                          {"constraints", e.constraints}};
}
}  // namespace

void registerPrefs(CLI::App& app, CliContext& ctx) {
    auto* prefs = app.add_subcommand("prefs", "View and change validated preferences.");
    prefs->require_subcommand(1);

    prefs->add_subcommand("list", "List every preference with its value and default.")->callback([&ctx] {
        auto store = openStore(ctx);
        if (!store) return fail(ctx, "prefs list", store.error());
        storage::PreferenceService svc(*store.value());
        auto all = svc.list();
        if (!all) return fail(ctx, "prefs list", all.error());
        nlohmann::json items = nlohmann::json::array();
        for (const auto& e : all.value()) items.push_back(entryJson(e));
        ctx.exitCode = emitSuccess("prefs list", nlohmann::json{{"preferences", items}});
    });

    {
        auto* cmd = prefs->add_subcommand("get", "Show one preference.");
        auto key = std::make_shared<std::string>();
        cmd->add_option("key", *key)->required();
        cmd->callback([&ctx, key] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "prefs get", store.error());
            storage::PreferenceService svc(*store.value());
            auto e = svc.get(*key);
            if (!e) return fail(ctx, "prefs get", e.error());
            ctx.exitCode = emitSuccess("prefs get", entryJson(e.value()));
        });
    }
    {
        auto* cmd = prefs->add_subcommand("set", "Change a preference (use 'none' to clear a nullable one).");
        auto key = std::make_shared<std::string>();
        auto value = std::make_shared<std::string>();
        cmd->add_option("key", *key)->required();
        cmd->add_option("value", *value)->required();
        cmd->callback([&ctx, key, value] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "prefs set", store.error());
            storage::PreferenceService svc(*store.value());
            auto e = svc.setFromText(*key, *value);
            if (!e) return fail(ctx, "prefs set", e.error());
            ctx.exitCode = emitSuccess("prefs set", entryJson(e.value()));
        });
    }
    {
        auto* cmd = prefs->add_subcommand("reset", "Restore a preference to its default.");
        auto key = std::make_shared<std::string>();
        cmd->add_option("key", *key)->required();
        cmd->callback([&ctx, key] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "prefs reset", store.error());
            storage::PreferenceService svc(*store.value());
            auto st = svc.reset(*key);
            if (!st) return fail(ctx, "prefs reset", st.error());
            auto e = svc.get(*key);
            if (!e) return fail(ctx, "prefs reset", e.error());
            ctx.exitCode = emitSuccess("prefs reset", entryJson(e.value()));
        });
    }
}

}  // namespace ludoris::cli
