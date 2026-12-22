// Persisting side of the hardware commands: snapshots are stored only when the user asks (`hardware save`).
#include "../commands.h"
#include "../store_access.h"
#include "../../inventory/hardware_service.h"
#include "../../inventory/snapshot_json.h"
#include "../../storage/preferences.h"
#include "../../storage/repositories.h"
#include "../../platform/uuid_gen.h"

namespace ludoris::cli {

void registerHardwareStore(CLI::App& app, CliContext& ctx) {
    auto* hw = app.get_subcommand("hardware");

    // ---- save ----
    {
        auto* cmd = hw->add_subcommand("save", "Collect a hardware snapshot and store it (snapshots are immutable once stored).");
        auto gamePath = std::make_shared<std::string>();
        cmd->add_option("--game-path", *gamePath, "Map storage for the volume holding this path instead of all fixed volumes.");
        cmd->callback([&ctx, gamePath] {
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "hardware save", store.error());
            std::optional<std::string> selected;
            {
                storage::PreferenceService prefs(*store.value());
                auto p = prefs.get("hardware.selected_adapter");
                if (p && p.value().value.is_string()) selected = p.value().value.get<std::string>();
            }
            inventory::SnapshotOptions o;
            o.selectedAdapterKey = selected;
            if (!gamePath->empty()) o.gameExecutablePath = pathFromUtf8(*gamePath);
            auto service = inventory::HardwareService::createDefault();
            auto snap = service.snapshot(o);
            if (!snap) return fail(ctx, "hardware save", snap.error());
            {
                auto g = store.value()->lock();
                auto st = storage::snapshots::insert(g.db(), snap.value());
                if (!st) return fail(ctx, "hardware save", st.error());
            }
            ctx.exitCode = emitSuccess("hardware save", nlohmann::json{{"stored", true}, {"snapshot", inventory::snapshotToJson(snap.value())}});
        });
    }

    // ---- snapshots ----
    {
        auto* cmd = hw->add_subcommand("snapshots", "List stored hardware snapshots (newest first), or show one.");
        auto id = std::make_shared<std::string>();
        auto pageSize = std::make_shared<int>(20);
        auto cursor = std::make_shared<std::string>();
        cmd->add_option("--id", *id, "Show this snapshot in full");
        cmd->add_option("--page-size", *pageSize, "Items per page (1-100)");
        cmd->add_option("--cursor", *cursor, "Cursor from a previous page");
        cmd->callback([&ctx, id, pageSize, cursor] {
            auto store = openStore(ctx, storage::OpenMode::ReadOnlyExisting);
            if (!store) return fail(ctx, "hardware snapshots", store.error());
            auto g = store.value()->lock();
            if (!id->empty()) {
                auto sid = SnapshotId::parse(*id);
                if (!sid) return fail(ctx, "hardware snapshots", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "'" + *id + "' is not a valid snapshot id."));
                auto snap = storage::snapshots::get(g.db(), *sid);
                if (!snap) return fail(ctx, "hardware snapshots", snap.error());
                ctx.exitCode = emitSuccess("hardware snapshots", inventory::snapshotToJson(snap.value()));
                return;
            }
            auto page = storage::snapshots::list(g.db(), *pageSize, cursor->empty() ? std::nullopt : std::optional<std::string>(*cursor));
            if (!page) return fail(ctx, "hardware snapshots", page.error());
            nlohmann::json items = nlohmann::json::array();
            for (const auto& s : page.value().items) {
                nlohmann::json gpus = nlohmann::json::array();
                for (const auto& gpu : s.gpus) gpus.push_back(gpu.name);
                items.push_back({{"id", s.id}, {"collectedUtc", s.collectedUtc}, {"osBuild", s.osBuild}, {"cpu", s.cpu.brand}, {"gpus", gpus}});
            }
            ctx.exitCode = emitSuccess("hardware snapshots", nlohmann::json{{"items", items},
                                                                           {"nextCursor", page.value().nextCursor ? nlohmann::json(*page.value().nextCursor) : nlohmann::json(nullptr)}});
        });
    }

    // ---- choose ----
    {
        auto* cmd = hw->add_subcommand("choose", "Choose the graphics adapter used for capture (stored as a preference); `--clear` returns to automatic.");
        auto key = std::make_shared<std::string>();
        auto clear = std::make_shared<bool>(false);
        cmd->add_option("--adapter", *key, "Adapter key from `hardware adapters` (e.g. pci:0000:01:00.0)");
        cmd->add_flag("--clear", *clear, "Use automatic selection");
        cmd->callback([&ctx, key, clear] {
            if (*clear == !key->empty()) {
                return fail(ctx, "hardware choose", makeError(ErrorCode::InvalidArgument, Subsystem::Cli, "Give either --adapter <key> or --clear."));
            }
            auto store = openStore(ctx);
            if (!store) return fail(ctx, "hardware choose", store.error());
            storage::PreferenceService prefs(*store.value());
            if (*clear) {
                auto r = prefs.reset("hardware.selected_adapter");
                if (!r) return fail(ctx, "hardware choose", r.error());
                ctx.exitCode = emitSuccess("hardware choose", nlohmann::json{{"selectedAdapter", nullptr}, {"mode", "automatic"}});
                return;
            }
            auto service = inventory::HardwareService::createDefault();
            auto gpu = service.resolveAdapterByKey(*key);
            if (!gpu) return fail(ctx, "hardware choose", gpu.error());
            auto r = prefs.set("hardware.selected_adapter", gpu.value().adapterKey);
            if (!r) return fail(ctx, "hardware choose", r.error());
            ctx.exitCode = emitSuccess("hardware choose", nlohmann::json{{"selectedAdapter", gpu.value().adapterKey}, {"name", gpu.value().name},
                                                                        {"mappingQuality", gpu.value().mappingQuality}});
        });
    }
}

}  // namespace ludoris::cli
