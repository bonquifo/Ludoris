#include "ratings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <regex>
#include <set>

namespace ludoris::analysis::game {

namespace {

constexpr double kBoostShortfall = 0.90;        // the highest clock seen against the rated boost
constexpr double kBar1WithoutResizing = 256.0 * 1024 * 1024;

std::string whole(double v) { return std::to_string(std::llround(v)); }

std::string ghz(double mhz) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f GHz", mhz / 1000.0);
    return text;
}

std::string linkWords(const Link& l) { return "PCIe " + std::to_string(l.generation) + ".0 x" + std::to_string(l.width); }

void graphicsLink(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (!in.gpuMaximum) return;
    HardwareCheck c{"gpu_link", "gpu", HardwareCheck::State::Unknown, "", ""};
    if (!in.gpuUnderLoad) {
        c.text = "Graphics card connection: not checked (the card was never busy while its connection was read)";
    } else if (in.gpuUnderLoad->width < in.gpuMaximum->width || in.gpuUnderLoad->generation < in.gpuMaximum->generation) {
        c.state = HardwareCheck::State::Below;
        c.text = "Graphics card connection at " + linkWords(*in.gpuUnderLoad) + " of " + linkWords(*in.gpuMaximum) + " (effect not measured)";
        c.advice = "See the motherboard manual: a drive or card in a slot that shares lanes with the graphics slot can halve them.";
        if (in.cpuPcieLanes) c.advice += " The processor provides " + std::to_string(*in.cpuPcieLanes) + " lanes.";
        c.brief = in.gpuUnderLoad->width < in.gpuMaximum->width
                      ? "Link x" + std::to_string(in.gpuUnderLoad->width) + " of x" + std::to_string(in.gpuMaximum->width)
                      : "Link PCIe " + std::to_string(in.gpuUnderLoad->generation) + " of " + std::to_string(in.gpuMaximum->generation);
    } else {
        c.state = HardwareCheck::State::Ok;
        c.text = "Graphics card connection at its full " + linkWords(*in.gpuMaximum);
    }
    out.push_back(std::move(c));
}

void memorySpeed(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (in.modules.empty()) return;
    HardwareCheck c{"memory_speed", "memory", HardwareCheck::State::Unknown, "", ""};
    std::optional<int> configured, rated;
    bool complete = true;
    for (const auto& m : in.modules) {
        if (!m.configuredMts || !m.ratedMts) {
            complete = false;
            continue;
        }
        if (!configured || *m.configuredMts < *configured) configured = m.configuredMts;
        if (!rated || *m.ratedMts < *rated) rated = m.ratedMts;
    }
    if (!complete || !configured) {
        c.text = "Memory speed: not checked (the mainboard does not report it for every module)";
        out.push_back(std::move(c));
        return;
    }
    if (*configured < *rated) {
        c.state = HardwareCheck::State::Below;
        c.text = "Memory at " + std::to_string(*configured) + " MT/s of its rated " + std::to_string(*rated) + " MT/s (effect not measured)";
        c.advice = "The memory profile (EXPO or XMP) may be off in the BIOS.";
        c.brief = std::to_string(*configured) + " of " + std::to_string(*rated) + " MT/s";
    } else {
        c.state = HardwareCheck::State::Ok;
        c.text = "Memory at " + std::to_string(*configured) + " MT/s, its rated speed or above";
    }
    if (in.cpuMemoryMts) {
        if (*configured > *in.cpuMemoryMts)
            c.text += "; above the processor's official " + std::to_string(*in.cpuMemoryMts) + ", which is normal with an EXPO or XMP profile";
        else if (*configured < *in.cpuMemoryMts)
            c.text += "; the processor officially takes " + std::to_string(*in.cpuMemoryMts);
    }
    out.push_back(std::move(c));
}

void memoryLayout(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (in.modules.empty()) return;
    HardwareCheck c{"memory_layout", "memory", HardwareCheck::State::Unknown, "", ""};
    std::set<std::string> channels;
    bool named = true;
    for (const auto& m : in.modules) {
        const auto channel = memoryChannelOf(m.locator, m.bankLocator);
        named = named && !channel.empty();
        channels.insert(channel);
    }
    if (in.modules.size() == 1) {
        c.state = HardwareCheck::State::Below;
        c.text = "One memory module, so one channel of at least two (effect not measured)";
        c.advice = "A second matching module gives the processor twice the memory bandwidth.";
        c.brief = "One memory channel";
    } else if (!named) {
        c.text = "Memory layout: not checked (the slot names do not say which channel each module uses)";
    } else if (channels.size() < 2) {
        c.state = HardwareCheck::State::Below;
        c.text = std::to_string(in.modules.size()) + " memory modules share one channel (effect not measured)";
        c.advice = "See the motherboard manual for the slots that use both channels.";
        c.brief = "One memory channel";
    } else {
        c.state = HardwareCheck::State::Ok;
        c.text = "Memory in " + std::to_string(channels.size()) + " channels";
        if (in.cpuMemoryChannels && *in.cpuMemoryChannels > static_cast<int>(channels.size()))
            c.text += " of the processor's " + std::to_string(*in.cpuMemoryChannels);
    }
    out.push_back(std::move(c));
}

void drives(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    // The game's drive first; another drive is listed only when it is below what it can do.
    auto sorted = in.drives;
    std::stable_sort(sorted.begin(), sorted.end(), [](const DriveLink& a, const DriveLink& b) { return a.holdsGame > b.holdsGame; });
    for (const auto& d : sorted) {
        const std::string name = d.holdsGame ? "The game's drive (" + d.volume + ")" : "Drive " + d.volume;
        HardwareCheck c{"drive_link", "disk", HardwareCheck::State::Unknown, "", ""};
        if (!d.negotiated || !d.maximum) continue;                 // SATA, USB and the like have no such link
        if (d.negotiated->width < d.maximum->width || d.negotiated->generation < d.maximum->generation) {
            c.state = HardwareCheck::State::Below;
            c.text = name + " connected at " + linkWords(*d.negotiated) + " of " + linkWords(*d.maximum) + " (effect not measured)";
            c.advice = "The slot may offer less than the drive can use; see the motherboard manual.";
            c.brief = "Drive link below its rating";
        } else if (d.holdsGame) {
            c.state = HardwareCheck::State::Ok;
            c.text = name + " connected at its full " + linkWords(*d.maximum);
        } else {
            continue;
        }
        out.push_back(std::move(c));
    }
}

void screen(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (!in.refreshHz) return;
    HardwareCheck c{"refresh", "display", HardwareCheck::State::Unknown, "", ""};
    if (!in.maxRefreshHz) {
        c.text = "Screen at " + whole(*in.refreshHz) + " Hz (its highest rate was not read)";
    } else if (*in.refreshHz < *in.maxRefreshHz - 1.0) {
        c.state = HardwareCheck::State::Below;
        c.text = "Screen running at " + whole(*in.refreshHz) + " Hz of " + whole(*in.maxRefreshHz) + " Hz";
        c.advice = "Windows display settings, Advanced display, sets the refresh rate.";
        c.brief = whole(*in.refreshHz) + " of " + whole(*in.maxRefreshHz) + " Hz";
    } else {
        c.state = HardwareCheck::State::Ok;
        c.text = "Screen at its highest " + whole(*in.maxRefreshHz) + " Hz";
    }
    out.push_back(std::move(c));
}

void powerLimit(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (!in.gpuPowerLimitW || !in.gpuDefaultPowerLimitW || *in.gpuDefaultPowerLimitW <= 0) return;
    HardwareCheck c{"gpu_power_limit", "gpu", HardwareCheck::State::Ok, "", ""};
    if (*in.gpuPowerLimitW < *in.gpuDefaultPowerLimitW * 0.99) {
        c.state = HardwareCheck::State::Below;
        c.text = "Graphics card power limit set to " + whole(*in.gpuPowerLimitW) + " W of its default " + whole(*in.gpuDefaultPowerLimitW) + " W";
        c.advice = "A tool that sets the card's power limit may be running.";
        c.brief = "Power limit " + whole(*in.gpuPowerLimitW) + " of " + whole(*in.gpuDefaultPowerLimitW) + " W";
    } else {
        c.text = "Graphics card power limit at " + whole(*in.gpuPowerLimitW) + " W, not lowered";
    }
    out.push_back(std::move(c));
}

void resizableBar(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    // Only for cards known to support it, so the advice can be followed.
    static const std::regex kSupports("RTX (30|40|50)[0-9]0");
    if (!in.bar1Bytes || !std::regex_search(in.gpuName, kSupports)) return;
    HardwareCheck c{"resizable_bar", "gpu", HardwareCheck::State::Ok, "Resizable BAR on", ""};
    if (*in.bar1Bytes <= kBar1WithoutResizing) {
        c.state = HardwareCheck::State::Below;
        c.text = "Resizable BAR is off (effect not measured)";
        c.advice = "It is a BIOS setting, often named \"Re-Size BAR\" or \"Above 4G decoding\".";
        c.brief = "Resizable BAR off";
    }
    out.push_back(std::move(c));
}

void boost(const RatingInputs& in, std::vector<HardwareCheck>& out) {
    if (!in.cpuClockMaxMhz) return;
    HardwareCheck c{"cpu_boost", "cpu", HardwareCheck::State::Unknown, "", ""};
    if (!in.cpuBoostMhz) {
        c.text = "Processor boost: not checked (" + (in.noProcessorFigures.empty() ? std::string("no rated clock is known") : in.noProcessorFigures) + ")";
    } else if (*in.cpuClockMaxMhz < *in.cpuBoostMhz * kBoostShortfall) {
        c.state = HardwareCheck::State::Below;
        c.text = "Processor reached " + ghz(*in.cpuClockMaxMhz) + " of its rated " + ghz(*in.cpuBoostMhz) + " boost while playing";
        c.advice = "Cooling, a power plan or a BIOS limit can hold a processor below its boost clock.";
        c.brief = "Boost " + ghz(*in.cpuClockMaxMhz) + " of " + ghz(*in.cpuBoostMhz);
    } else {
        c.state = HardwareCheck::State::Ok;
        c.text = "Processor reached " + ghz(*in.cpuClockMaxMhz) + ", close to or above its rated " + ghz(*in.cpuBoostMhz) + " boost";
    }
    out.push_back(std::move(c));
}

}  // namespace

std::optional<Link> parseLink(const std::string& text) {
    static const std::regex kLink(R"((?:Gen|PCIe )\s*([1-9])(?:\.0)? x([0-9]{1,2}))");
    std::smatch m;
    if (!std::regex_search(text, m, kLink)) return std::nullopt;
    return Link{std::stoi(m[1].str()), std::stoi(m[2].str())};
}

std::string memoryChannelOf(const std::string& locator, const std::string& bankLocator) {
    const std::string both = bankLocator + " " + locator;
    static const std::regex kNamed(R"(channel[ _-]?([a-h0-9])(?![a-z0-9]))", std::regex::icase);
    static const std::regex kController(R"(controller[ _-]?([0-9]))", std::regex::icase);
    static const std::regex kSlot(R"(DIMM[ _]?([A-H])[0-9])", std::regex::icase);
    std::smatch m;
    std::string channel;
    if (std::regex_search(both, m, kNamed) || std::regex_search(both, m, kSlot)) channel = m[1].str();
    if (channel.empty()) return {};
    std::transform(channel.begin(), channel.end(), channel.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    // Two controllers each name their first channel "A".
    if (std::regex_search(both, m, kController)) channel = m[1].str() + channel;
    return channel;
}

std::vector<HardwareCheck> checkRatings(const RatingInputs& in) {
    std::vector<HardwareCheck> out;
    graphicsLink(in, out);
    powerLimit(in, out);
    resizableBar(in, out);
    memorySpeed(in, out);
    memoryLayout(in, out);
    boost(in, out);
    drives(in, out);
    screen(in, out);
    return out;
}

}  // namespace ludoris::analysis::game
