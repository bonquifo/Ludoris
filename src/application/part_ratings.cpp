#include "part_ratings.h"

#include <cstdio>
#include <set>

namespace ludoris::application {

namespace game = analysis::game;

namespace {

std::string ghz(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f GHz", value);
    return text;
}

}  // namespace

std::string recordingGpuKey(const HardwareSnapshot& snapshot) {
    std::string only;
    int nvidia = 0;
    for (const auto& gpu : snapshot.gpus) {
        if (gpu.isSoftware || !gpu.isNvidia) continue;
        if (gpu.selectedForCapture) return gpu.adapterKey;
        only = gpu.adapterKey;
        ++nvidia;
    }
    return nvidia == 1 ? only : std::string();
}

SnapshotRatings ratingsOfSnapshot(const HardwareSnapshot& snapshot, const std::string& gpuKey, const std::string& gameDrive) {
    SnapshotRatings out;
    auto& in = out.inputs;
    for (const auto& gpu : snapshot.gpus) {
        if (gpu.adapterKey != gpuKey) continue;
        in.gpuName = gpu.name;
        if (gpu.pcieMaximum.hasValue()) in.gpuMaximum = game::parseLink(*gpu.pcieMaximum.value);
        if (gpu.powerLimitWatts.hasValue()) in.gpuPowerLimitW = *gpu.powerLimitWatts.value;
        if (gpu.defaultPowerLimitWatts.hasValue()) in.gpuDefaultPowerLimitW = *gpu.defaultPowerLimitWatts.value;
        if (gpu.bar1Bytes.hasValue()) in.bar1Bytes = static_cast<double>(*gpu.bar1Bytes.value);
    }
    for (const auto& m : snapshot.memory.modules) {
        game::ModuleRating module{m.locator, m.bankLocator, std::nullopt, std::nullopt};
        if (m.configuredSpeedMtPerS.hasValue()) module.configuredMts = *m.configuredSpeedMtPerS.value;
        if (m.speedMtPerS.hasValue()) module.ratedMts = *m.speedMtPerS.value;
        in.modules.push_back(std::move(module));
    }
    out.processor = inventory::matchProcessor(inventory::shippedProcessorTable(), snapshot.cpu);
    if (const auto& spec = out.processor.spec) {
        in.cpuMemoryMts = spec->memoryMts;
        in.cpuPcieLanes = spec->pcieLanes;
        in.cpuMemoryChannels = spec->memoryChannels;
        if (spec->boostGhz) in.cpuBoostMhz = *spec->boostGhz * 1000.0;
    }
    in.noProcessorFigures = out.processor.reason;

    // The game's drive first; volumes on one physical drive are one drive.
    std::set<int> listed;
    const auto addDrives = [&](bool holdsGame) {
        for (const auto& volume : snapshot.storage) {
            if ((!gameDrive.empty() && volume.volume == gameDrive) != holdsGame) continue;
            if (volume.physicalDriveNumber.hasValue() && !listed.insert(*volume.physicalDriveNumber.value).second) continue;
            game::DriveLink drive;
            drive.volume = volume.volume;
            drive.holdsGame = holdsGame;
            if (volume.linkNegotiated.hasValue()) drive.negotiated = game::parseLink(*volume.linkNegotiated.value);
            if (volume.linkMaximum.hasValue()) drive.maximum = game::parseLink(*volume.linkMaximum.value);
            in.drives.push_back(std::move(drive));
        }
    };
    addDrives(true);
    addDrives(false);
    return out;
}

std::vector<std::pair<std::string, std::string>> ratedRows(const inventory::ProcessorMatch& processor) {
    std::vector<std::pair<std::string, std::string>> rows;
    const auto& spec = processor.spec;
    if (!spec) {
        rows.emplace_back("Rated figures", "None: " + processor.reason);
        return rows;
    }
    if (spec->baseGhz) rows.emplace_back("Rated clock", ghz(*spec->baseGhz) + (spec->boostGhz ? ", boost " + ghz(*spec->boostGhz) : std::string()));
    if (spec->ratedPowerW)
        rows.emplace_back("Rated power", std::to_string(*spec->ratedPowerW) + " W" +
                                             (spec->turboPowerW ? ", up to " + std::to_string(*spec->turboPowerW) + " W" : std::string()));
    if (spec->memoryMts)
        rows.emplace_back("Official memory", spec->memoryType + " " + std::to_string(*spec->memoryMts) + " MT/s" +
                                                 (spec->memoryChannels ? ", " + std::to_string(*spec->memoryChannels) + " channels" : std::string()));
    if (spec->pcieLanes)
        rows.emplace_back("PCIe", (spec->pcieGen ? std::to_string(*spec->pcieGen) + ".0, " : std::string()) + std::to_string(*spec->pcieLanes) + " lanes");
    if (spec->maxTempC) rows.emplace_back("Maximum temperature", std::to_string(*spec->maxTempC) + " \xC2\xB0" "C");
    rows.emplace_back("Figures from", spec->source);
    return rows;
}

std::vector<game::HardwareCheck> belowRating(const HardwareSnapshot& snapshot, const std::string& gpuKey) {
    auto in = ratingsOfSnapshot(snapshot, gpuKey, {}).inputs;
    in.gpuMaximum.reset();   // the link is judged only under load, which a snapshot does not say
    std::vector<game::HardwareCheck> out;
    for (auto& check : game::checkRatings(in))
        if (check.state == game::HardwareCheck::State::Below) out.push_back(std::move(check));
    return out;
}

}  // namespace ludoris::application
