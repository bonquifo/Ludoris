#include "../commands.h"

#include "../../application/pc_model.h"
#include "../../inventory/hardware_service.h"
#include "../../inventory/snapshot_json.h"
#include "../../inventory/text_util.h"

#include <filesystem>
#include <optional>
#include <string>

namespace ludoris::cli {

namespace {

struct HardwareArgs {
    std::string gamePath;
    std::string adapterKey;
};

inventory::SnapshotOptions toOptions(const HardwareArgs& a) {
    inventory::SnapshotOptions o;
    if (!a.gamePath.empty()) o.gameExecutablePath = std::filesystem::path(inventory::utf8ToWide(a.gamePath));
    if (!a.adapterKey.empty()) o.selectedAdapterKey = a.adapterKey;
    return o;
}

}  // namespace

void registerHardware(CLI::App& app, CliContext& ctx) {
    auto* hw = app.add_subcommand("hardware", "Hardware inventory, GPU adapters and capability probing (read-only).");
    hw->require_subcommand(1);
    auto args = std::make_shared<HardwareArgs>();

    auto* snapshot = hw->add_subcommand("snapshot", "Collect a hardware snapshot now and print it as JSON (nothing is stored).");
    snapshot->add_option("--game-path", args->gamePath, "Map storage for the volume holding this path instead of all fixed volumes.");
    snapshot->add_option("--adapter", args->adapterKey, "Adapter key (pci:0000:01:00.0) to mark as selected for capture.");
    snapshot->callback([&ctx, args] {
        auto service = inventory::HardwareService::createDefault();
        auto snap = service.snapshot(toOptions(*args));
        if (!snap) {
            ctx.exitCode = emitError("hardware snapshot", snap.error(), ctx.verbose);
            return;
        }
        ctx.exitCode = emitSuccess("hardware snapshot", inventory::snapshotToJson(snap.value()));
    });

    auto* diagram = hw->add_subcommand("diagram", "Print the parts of this PC and their connections, as the drawing shows them.");
    diagram->add_option("--game-path", args->gamePath, "Mark the drive holding this program.");
    diagram->callback([&ctx, args] {
        auto service = inventory::HardwareService::createDefault();
        // All fixed drives are listed; the game path only marks one of them.
        inventory::SnapshotOptions options = toOptions(*args);
        options.gameExecutablePath.reset();
        auto snap = service.snapshot(options);
        if (!snap) {
            ctx.exitCode = emitError("hardware diagram", snap.error(), ctx.verbose);
            return;
        }
        const std::optional<std::string> game = args->gamePath.empty() ? std::nullopt : std::optional<std::string>(args->gamePath);
        ctx.exitCode = emitSuccess("hardware diagram", nlohmann::json(application::buildPcModel(snap.value(), game)));
    });

    auto* adapters = hw->add_subcommand("adapters", "List graphics adapters with their stable keys and NVML mapping quality.");
    adapters->add_option("--adapter", args->adapterKey, "Adapter key to mark as selected for capture.");
    adapters->callback([&ctx, args] {
        auto service = inventory::HardwareService::createDefault();
        std::optional<std::string> selected;
        if (!args->adapterKey.empty()) selected = args->adapterKey;
        auto list = service.listAdapters(selected);
        if (!list) {
            ctx.exitCode = emitError("hardware adapters", list.error(), ctx.verbose);
            return;
        }
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& g : list.value()) arr.push_back(inventory::gpuToJson(g));
        ctx.exitCode = emitSuccess("hardware adapters", nlohmann::json{{"adapters", arr}});
    });

    auto* caps = hw->add_subcommand("capabilities", "Probe every capability once and print its status, reason and remediation.");
    caps->callback([&ctx] {
        auto service = inventory::HardwareService::createDefault();
        const auto reg = service.probeCapabilities();
        ctx.exitCode = emitSuccess("hardware capabilities", nlohmann::json{{"capabilities", reg.all()}});
    });

    auto idArg = std::make_shared<std::string>();
    auto* explain = hw->add_subcommand("explain", "Explain in plain language why a capability is unavailable and what the user can do.");
    explain->add_option("capability_id", *idArg, "Capability id, e.g. etw.realtime_rights")->required();
    explain->callback([&ctx, idArg] {
        auto service = inventory::HardwareService::createDefault();
        auto e = service.explainUnavailable(*idArg);
        if (!e) {
            ctx.exitCode = emitError("hardware explain", e.error(), ctx.verbose);
            return;
        }
        ctx.exitCode = emitSuccess("hardware explain", e.value());
    });
}

}  // namespace ludoris::cli
