#pragma once
// GAME_SUMMARY_PLAN §7: the shipped table of rated processor figures (data\processors.csv, built from a specification
// workbook by tools\hardware-table; each row names its source). It gives the ratings a processor does not report itself. It never gives or produces a frame rate. A processor that is
// not in it has no rated figures; nothing is guessed from a similar name.
#include "../domain/dto/hardware.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::inventory {

struct ProcessorSpec {
    std::string vendor;                       // AMD | Intel
    std::string model;                        // "Ryzen 9 9950X", "Core i9-14900K"
    std::string family, codename, microarchitecture, launch, socket;
    std::optional<int> cores, threads, performanceCores, efficiencyCores, ccds;
    std::optional<double> baseGhz, boostGhz, l2Mb, l3Mb;
    bool x3d = false;
    std::optional<int> ratedPowerW, turboPowerW, maxTempC;
    std::string memoryType;
    std::optional<int> memoryMts, memoryChannels, pcieGen, pcieLanes;
    std::string integratedGraphics;
    std::optional<bool> unlocked;
    std::string source;                       // "Intel ARK", "AMD specifications", ...
};

struct ProcessorTable {
    std::vector<ProcessorSpec> rows;
    std::string generated;                    // the date in the file's header
    std::string problem;                      // why there are no rows; empty when the table was read
};

// A file with any invalid row gives no rows at all, and says which row and why.
ProcessorTable parseProcessorTable(std::string_view csv);
ProcessorTable loadProcessorTable(const std::filesystem::path& file);
// data\processors.csv beside the running program, read once.
const ProcessorTable& shippedProcessorTable();

// "AMD Ryzen 9 9950X 16-Core Processor" and "13th Gen Intel(R) Core(TM) i9-13900K" to the model name, lower case.
std::string processorModelName(std::string_view brand);

struct ProcessorMatch {
    std::optional<ProcessorSpec> spec;
    std::string reason;                       // why there is none
};
// Only an exact match on the model name counts, and the processor's family and model number must not contradict the row.
ProcessorMatch matchProcessor(const ProcessorTable& table, const CpuInfo& cpu);

}  // namespace ludoris::inventory
