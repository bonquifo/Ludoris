#include "hardware_view.h"

#include "format.h"
#include "part_ratings.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>

namespace ludoris::application {

namespace {

constexpr const char* kTimes = " \xC3\x97 ";   // " × "

std::string textOf(const Measured<std::string>& value) {
    return value.hasValue() && !value.value->empty() ? *value.value : std::string(kDash);
}

// "PCIe 4.0 x4" or NVML's "Gen4 x16" as printed on a box: "PCIe 4.0 ×16".
std::string link(const Measured<std::string>& value) {
    std::string text = textOf(value);
    if (text.size() > 3 && text.starts_with("Gen") && text[3] >= '1' && text[3] <= '9')
        text = "PCIe " + text.substr(3, 1) + ".0" + text.substr(4);
    if (const auto at = text.find(" x"); at != std::string::npos) text.replace(at + 1, 1, "\xC3\x97");
    return text;
}

HardwareCard graphicsCard(const HardwareSnapshot& snapshot, const std::optional<std::string>& preferred, HardwareView& view) {
    std::vector<const GpuInfo*> nvidia;
    for (const auto& gpu : snapshot.gpus) {
        if (gpu.isSoftware) continue;
        if (gpu.isNvidia) nvidia.push_back(&gpu);
        else view.otherAdapters += (view.otherAdapters.empty() ? "" : ", ") + gpu.name;
    }
    const GpuInfo* chosen = nvidia.size() == 1 ? nvidia.front() : nullptr;
    for (const auto* gpu : nvidia)
        if (preferred && gpu->adapterKey == *preferred) chosen = gpu;
    for (const auto* gpu : nvidia) view.nvidiaAdapters.push_back({gpu->adapterKey, gpu->name, gpu == chosen});

    HardwareCard card{"gpu", "GRAPHICS CARD", "No NVIDIA graphics card", "Not found", false, {}};
    if (nvidia.empty()) {
        card.rows = {{"Recording", "Unavailable without an NVIDIA card"}};
        return card;
    }
    if (!chosen) {
        card.title = std::to_string(nvidia.size()) + " NVIDIA graphics cards";
        card.tag = "Choose one";
        card.rows = {{"Selected for capture", "Not chosen"}};
        return card;
    }
    card.title = chosen->name;
    card.tag = "Selected";
    card.highlight = true;
    card.rows = {{"Video memory", videoMemoryText(chosen->dedicatedVramBytes)},
                 {"Interface capability", link(chosen->pcieMaximum)},
                 {"Driver", textOf(chosen->driverVersion)},
                 {"Selected for capture", chosen->nvmlIndex ? "GPU " + std::to_string(*chosen->nvmlIndex) : std::string(kDash)}};
    return card;
}

HardwareCard processorCard(const HardwareSnapshot& snapshot) {
    const auto& cpu = snapshot.cpu;
    const bool counted = cpu.physicalCores > 0 && cpu.logicalProcessors > 0;
    return {"chip",
            "PROCESSOR",
            cpu.brand.empty() ? std::string("Processor not identified") : cpu.brand,
            "Detected",
            false,
            {{"Cores / threads",
              counted ? std::to_string(cpu.physicalCores) + " / " + std::to_string(cpu.logicalProcessors) : std::string(kDash)},
             {"L3 cache", cacheText(cpu.l3Bytes)},
             {"Architecture", textOf(cpu.microarchitecture)}}};
}

HardwareCard memoryCard(const HardwareSnapshot& snapshot) {
    const auto& memory = snapshot.memory;
    std::map<std::int64_t, int> sizes;
    std::string type;
    std::vector<int> rates;
    for (const auto& module : memory.modules) {
        if (module.sizeBytes.hasValue()) ++sizes[*module.sizeBytes.value];
        if (module.type.hasValue() && type.empty()) type = *module.type.value;
        const auto& rate = module.configuredSpeedMtPerS.hasValue() ? module.configuredSpeedMtPerS : module.speedMtPerS;
        if (rate.hasValue()) rates.push_back(*rate.value);
    }
    std::string total = memory.installedPhysicalBytes.hasValue() ? bytes(*memory.installedPhysicalBytes.value)
                        : memory.countersStatus == MetricStatus::Ok ? bytes(memory.totalPhysical.value)
                                                                    : std::string("Unknown amount");
    if (!type.empty()) total += " " + type;

    std::string configuration;
    for (const auto& [size, count] : sizes)
        configuration += (configuration.empty() ? "" : " + ") + std::to_string(count) + kTimes + bytes(size);
    std::string rate = kDash;
    if (!rates.empty()) {
        const auto [low, high] = std::minmax_element(rates.begin(), rates.end());
        rate = number(*low, 0) + (*low != *high ? "\xE2\x80\x93" + number(*high, 0) : std::string()) + " MT/s";
    }
    return {"ram",
            "SYSTEM MEMORY",
            total,
            "Detected",
            false,
            {{"Configuration", configuration.empty() ? std::string(kDash) : configuration},
             {"Transfer rate", rate},
             {"Memory channels", memory.channelMode.hasValue() ? *memory.channelMode.value : std::string("Unknown")}}};
}

HardwareCard storageCard(const HardwareSnapshot& snapshot, bool forGame) {
    HardwareCard card{"disk", forGame ? "GAME STORAGE" : "STORAGE", "No fixed drive found", "Not found", false, {}};
    if (snapshot.storage.empty()) return card;
    const auto& first = snapshot.storage.front();
    if (first.mappingStatus == MetricStatus::Ambiguous) {
        card.title = "Drive not identified";
        card.tag = "Ambiguous";
    } else {
        std::string title = first.deviceCapacityBytes.hasValue() ? bytes(*first.deviceCapacityBytes.value) : std::string();
        for (const auto* part : {&first.busType, &first.mediaType})
            if (part->hasValue() && *part->value != "Unspecified") title += (title.empty() ? "" : " ") + *part->value;
        card.title = title.empty() ? std::string("Drive") : title;
        card.tag = "Detected";
    }
    card.rows = {{"Volume", first.volume},
                 {"Link capability", link(first.linkMaximum)},
                 {"Available space",
                  first.volumeSpaceStatus == MetricStatus::Ok ? bytes(first.volumeFreeBytes.value) : std::string(kDash)}};
    std::string others;
    for (std::size_t i = 1; i < snapshot.storage.size(); ++i)
        others += (others.empty() ? "" : ", ") + snapshot.storage[i].volume;
    if (!others.empty()) card.rows.emplace_back("Other volumes", others);
    return card;
}

std::string windowsName(const std::string& build) {
    // "10.0.26300.1": Windows 11 keeps major version 10 and starts at build 22000.
    int number = 0;
    const auto first = build.find('.');
    const auto second = first == std::string::npos ? first : build.find('.', first + 1);
    if (second != std::string::npos)
        (void)std::from_chars(build.data() + second + 1, build.data() + build.size(), number);
    return number >= 22000 ? "Windows 11" : number > 0 ? "Windows 10" : "Windows";
}

}  // namespace

// The collector reports the size of one cache and, in the reason, how many there are.
std::string cacheText(const Measured<std::int64_t>& value) {
    if (!value.hasValue()) return kDash;
    static constexpr std::string_view kPrefix = "per instance; ";
    int count = 1;
    if (value.reason.starts_with(kPrefix)) {
        const char* first = value.reason.data() + kPrefix.size();
        (void)std::from_chars(first, value.reason.data() + value.reason.size(), count);
    }
    const std::string one = bytes(*value.value);
    return count > 1 ? std::to_string(count) + kTimes + one : one;
}

// Windows reports the memory a program can use, which is a little under the figure on the box. When rounding would hide
// that, the figure is shown as it is and called usable.
std::string videoMemoryText(const Measured<std::int64_t>& value) {
    if (!value.hasValue()) return kDash;
    const double gib = static_cast<double>(*value.value) / (1024.0 * 1024.0 * 1024.0);
    if (gib >= 10 && std::fabs(gib - std::round(gib)) > 0.25) return number(gib, 1) + " GB usable";
    return bytes(*value.value);
}

HardwareView buildHardwareView(const HardwareSnapshot& snapshot, const std::optional<std::string>& preferredAdapter,
                               bool forGame) {
    HardwareView view;
    view.cards.push_back(graphicsCard(snapshot, preferredAdapter, view));
    view.cards.push_back(processorCard(snapshot));
    view.cards.push_back(memoryCard(snapshot));
    view.cards.push_back(storageCard(snapshot, forGame));

    // GAME_SUMMARY_PLAN §6 and §7: rated figures on the processor, and what is below its rating on the part's card.
    const auto gpu = recordingGpuKey(snapshot);
    for (const auto& row : ratedRows(ratingsOfSnapshot(snapshot, gpu, {}).processor)) view.cards[1].rows.push_back(row);
    for (const auto& check : belowRating(snapshot, gpu)) {
        const std::size_t card = check.part == "gpu" ? 0 : check.part == "cpu" ? 1 : check.part == "memory" ? 2 : 3;
        view.cards[card].rows.emplace_back("", "Below rating: " + check.text + ". " + check.advice);
    }
    view.subtitle = "This PC / " + windowsName(snapshot.osBuild) +
                    (view.nvidiaAdapters.empty() ? std::string() : std::string(kDot) + "NVIDIA graphics");
    return view;
}

}  // namespace ludoris::application
