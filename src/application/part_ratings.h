#pragma once
// GAME_SUMMARY_PLAN §6 and §7: what one hardware snapshot and the processor table say about the parts. The game page
// adds what a recording measured; My hardware shows only what can be told without playing.
#include "../analysis/game/ratings.h"
#include "../domain/dto/hardware.h"
#include "../inventory/processor_table.h"

#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct SnapshotRatings {
    analysis::game::RatingInputs inputs;      // no link under load, no screen, no clock reached
    inventory::ProcessorMatch processor;
};

// `gameDrive` is "D:" or empty.
SnapshotRatings ratingsOfSnapshot(const HardwareSnapshot& snapshot, const std::string& gpuKey, const std::string& gameDrive);

// The processor's rated figures as {label, value}, with where they come from; one row saying why there are none.
std::vector<std::pair<std::string, std::string>> ratedRows(const inventory::ProcessorMatch& processor);

// The parts that are below their rating by what the snapshot alone can tell.
std::vector<analysis::game::HardwareCheck> belowRating(const HardwareSnapshot& snapshot, const std::string& gpuKey);

// The card recordings are made on: the selected one, else the only NVIDIA one.
std::string recordingGpuKey(const HardwareSnapshot& snapshot);

}  // namespace ludoris::application
