#include "pc_model.h"

#include "format.h"
#include "hardware_view.h"
#include "part_ratings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

namespace ludoris::application {
namespace {

constexpr const char* kPsuReason = "Windows does not report the power supply";

// "Gen4 x16" (NVML) or "PCIe 4.0 x4" as printed on a box.
std::string pcieLabel(const Measured<std::string>& value) {
    if (!value.hasValue() || value.value->empty()) return {};
    std::string text = *value.value;
    if (text.size() > 3 && text.starts_with("Gen") && std::isdigit(static_cast<unsigned char>(text[3])))
        text = "PCIe " + text.substr(3, 1) + ".0" + text.substr(4);
    return text;
}

std::string text(const Measured<std::string>& value) { return value.hasValue() ? *value.value : std::string(); }

void add(std::vector<std::string>& lines, const std::string& line) {
    if (!line.empty()) lines.push_back(line);
}

std::string joinWords(std::initializer_list<std::string> words) {
    std::string out;
    for (const auto& w : words)
        if (!w.empty()) out += (out.empty() ? "" : " ") + w;
    return out;
}

char driveLetter(const std::string& path) {
    return path.size() > 1 && path[1] == ':' ? static_cast<char>(std::toupper(static_cast<unsigned char>(path[0]))) : 0;
}

void board(const HardwareSnapshot& s, PcModel& model) {
    PcComponent c;
    c.id = "board";
    c.kind = PcKind::Board;
    c.source = "SMBIOS";
    const std::string maker = text(s.platform.boardManufacturer);
    const std::string product = text(s.platform.boardProduct);
    c.title = model.formFactor == "laptop" ? "Laptop mainboard" : "Mainboard";
    add(c.lines, joinWords({maker, product}));
    if (c.lines.empty()) {
        c.status = s.platform.boardProduct.status == MetricStatus::Ok ? MetricStatus::NotCollected : s.platform.boardProduct.status;
        c.reason = s.platform.boardProduct.reason;
    }
    model.components.push_back(std::move(c));
}

void processor(const HardwareSnapshot& s, PcModel& model) {
    PcComponent c;
    c.id = "cpu";
    c.kind = PcKind::Processor;
    c.source = "Windows processor information";
    c.title = s.cpu.brand.empty() ? std::string("Processor not identified") : s.cpu.brand;
    if (s.cpu.physicalCores > 0 && s.cpu.logicalProcessors > 0)
        c.lines.push_back(std::to_string(s.cpu.physicalCores) + " cores, " + std::to_string(s.cpu.logicalProcessors) + " threads");
    if (s.cpu.l3Bytes.hasValue()) c.lines.push_back(cacheText(s.cpu.l3Bytes) + " L3 cache");
    add(c.lines, text(s.cpu.microarchitecture));
    for (const auto& [label, value] : ratedRows(inventory::matchProcessor(inventory::shippedProcessorTable(), s.cpu)))
        c.lines.push_back(label + ": " + value);
    model.components.push_back(std::move(c));
}

void memory(const HardwareSnapshot& s, PcModel& model) {
    std::vector<const MemoryModule*> modules;
    for (const auto& m : s.memory.modules) modules.push_back(&m);
    // Firmware lists every slot; older snapshots only the modules that were in them.
    std::vector<MemorySlot> slots = s.platform.memorySlots;
    if (slots.empty())
        for (const auto* m : modules) slots.push_back({m->locator, true, m->sizeBytes});

    std::size_t next = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        PcComponent c;
        c.id = "mem" + std::to_string(i);
        c.kind = PcKind::MemorySlot;
        c.source = "SMBIOS";
        std::string linkLabel;
        if (!slots[i].populated) {
            c.empty = true;
            c.title = "Empty memory slot";
        } else {
            const MemoryModule* module = next < modules.size() ? modules[next++] : nullptr;
            const std::string type = module ? text(module->type) : std::string();
            c.title = joinWords({slots[i].sizeBytes.hasValue() ? bytes(*slots[i].sizeBytes.value) : std::string(), type, "memory"});
            if (module) {
                const auto& rate = module->configuredSpeedMtPerS.hasValue() ? module->configuredSpeedMtPerS : module->speedMtPerS;
                if (rate.hasValue()) {
                    c.lines.push_back(number(*rate.value, 0) + " MT/s");
                    linkLabel = joinWords({type, number(*rate.value, 0) + " MT/s"});
                }
                const std::string maker = text(module->manufacturer) == "Unknown" ? std::string() : text(module->manufacturer);
                add(c.lines, joinWords({maker, text(module->partNumber)}));
            }
            model.links.push_back({c.id, "cpu", PcLinkKind::Memory, linkLabel});
        }
        add(c.lines, slots[i].locator);
        model.components.push_back(std::move(c));
    }
}

// "x8" at the end of a link label, as a number; 0 when it has none.
int lanesOf(const std::string& label) {
    const auto at = label.rfind(" x");
    if (at == std::string::npos) return 0;
    int lanes = 0;
    for (std::size_t i = at + 2; i < label.size() && std::isdigit(static_cast<unsigned char>(label[i])); ++i)
        lanes = lanes * 10 + (label[i] - '0');
    return lanes;
}

// The lanes are as measured. The generation drops while a card is idle, so a lower one is given as "up to" the maximum.
std::string cardLink(const GpuInfo& g) {
    const std::string now = pcieLabel(g.pcieCurrent);
    const std::string most = pcieLabel(g.pcieMaximum);
    if (now.empty()) return most;
    const auto lanes = now.find(" x");
    const auto mostLanes = most.find(" x");
    if (lanes == std::string::npos || mostLanes == std::string::npos || now.substr(0, lanes) == most.substr(0, mostLanes)) return now;
    return most.substr(0, mostLanes) + now.substr(lanes) + " when busy";
}

void graphics(const HardwareSnapshot& s, PcModel& model, std::map<std::string, std::string>& byLuid) {
    int nvidia = 0;
    for (const auto& g : s.gpus)
        if (!g.isSoftware && g.isNvidia) ++nvidia;
    int index = 0;
    for (const auto& g : s.gpus) {
        if (g.isSoftware) continue;
        PcComponent c;
        c.id = "gpu" + std::to_string(index++);
        c.kind = PcKind::Graphics;
        c.source = g.nvmlIndex ? "Windows (DXGI) and NVIDIA's driver (NVML)" : "Windows (DXGI)";
        c.title = g.name;
        c.integrated = g.integrated.hasValue() && *g.integrated.value;
        c.usedForRecording = g.selectedForCapture || (nvidia == 1 && g.isNvidia);
        if (c.integrated) c.lines.push_back("Built into the processor; uses system memory");
        else if (g.dedicatedVramBytes.hasValue()) c.lines.push_back(videoMemoryText(g.dedicatedVramBytes) + " video memory");
        if (const auto link = pcieLabel(g.pcieMaximum); !link.empty()) c.lines.push_back("Up to " + link);
        if (g.powerLimitWatts.hasValue()) c.lines.push_back("Power limit " + number(*g.powerLimitWatts.value, 0) + " W");
        if (g.fanCount.hasValue()) {
            c.fans = *g.fanCount.value;
            c.lines.push_back(std::to_string(*g.fanCount.value) + (*g.fanCount.value == 1 ? " fan" : " fans"));
        }
        if (g.driverVersion.hasValue()) c.lines.push_back("Driver " + *g.driverVersion.value);
        const int now = lanesOf(pcieLabel(g.pcieCurrent));
        const int most = lanesOf(pcieLabel(g.pcieMaximum));
        if (!c.integrated && now > 0 && most > now)
            c.warning = "Running on " + std::to_string(now) + " of " + std::to_string(most) + " PCIe lanes";
        if (!c.integrated) {
            model.links.push_back({c.id, "cpu", PcLinkKind::Pcie, cardLink(g)});
        }
        byLuid[g.luid] = c.id;
        model.components.push_back(std::move(c));
    }
}

void drives(const HardwareSnapshot& s, PcModel& model, const std::optional<std::string>& gameExecutable) {
    const char game = gameExecutable ? driveLetter(*gameExecutable) : 0;
    // Volumes on one physical drive are one drive.
    std::vector<std::vector<const StorageInfo*>> groups;
    std::map<int, std::size_t> byNumber;
    for (const auto& v : s.storage) {
        if (v.physicalDriveNumber.hasValue()) {
            const auto found = byNumber.find(*v.physicalDriveNumber.value);
            if (found != byNumber.end()) {
                groups[found->second].push_back(&v);
                continue;
            }
            byNumber[*v.physicalDriveNumber.value] = groups.size();
        }
        groups.push_back({&v});
    }
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const StorageInfo& first = *groups[i].front();
        PcComponent c;
        c.id = "drive" + std::to_string(i);
        c.kind = PcKind::Drive;
        c.source = "Windows storage information";
        const std::string model_ = text(first.deviceModel);
        const std::string bus = text(first.busType);
        const std::string media = text(first.mediaType) == "Unspecified" ? std::string() : text(first.mediaType);
        const std::string size = first.deviceCapacityBytes.hasValue() ? bytes(*first.deviceCapacityBytes.value) : std::string();
        c.title = model_.empty() ? joinWords({size, bus, media.empty() ? std::string("drive") : media}) : model_;
        if (!model_.empty()) add(c.lines, joinWords({size, bus, media}));
        std::string volumes;
        for (const auto* v : groups[i]) {
            volumes += (volumes.empty() ? "" : ", ") + v->volume;
            if (game != 0 && driveLetter(v->volume + "\\") == game) c.holdsGame = true;
        }
        add(c.lines, volumes);
        if (first.mappingStatus == MetricStatus::Ambiguous) {
            c.status = MetricStatus::Ambiguous;
            c.reason = first.mappingNote;
        }
        if (const auto link = pcieLabel(first.linkNegotiated); !link.empty()) add(c.lines, link);
        const PcLinkKind kind = bus == "USB" ? PcLinkKind::Usb : bus == "NVMe" ? PcLinkKind::Pcie : PcLinkKind::Sata;
        std::string label = kind == PcLinkKind::Pcie ? pcieLabel(first.linkNegotiated) : std::string();
        if (label.empty()) label = bus;
        model.links.push_back({c.id, kind == PcLinkKind::Pcie ? "cpu" : "board", kind, label});
        model.components.push_back(std::move(c));
    }
}

void displays(const HardwareSnapshot& s, PcModel& model, const std::map<std::string, std::string>& byLuid) {
    for (std::size_t i = 0; i < s.displays.size(); ++i) {
        const DisplayInfo& d = s.displays[i];
        PcComponent c;
        c.id = "display" + std::to_string(i);
        c.kind = PcKind::Display;
        c.source = "Windows display settings";
        const std::string name = text(d.monitorName);
        const bool internal = text(d.connection) == "internal";
        c.title = !name.empty() ? name : internal ? std::string("Built-in screen") : "Display " + std::to_string(i + 1);
        std::string mode = std::to_string(d.width) + " \xC3\x97 " + std::to_string(d.height);
        if (d.refreshHz.hasValue()) mode += " at " + number(*d.refreshHz.value, std::abs(*d.refreshHz.value - std::round(*d.refreshHz.value)) < 0.05 ? 0 : 1) + " Hz";
        c.lines.push_back(mode);
        if (d.hdrEnabled.hasValue() && *d.hdrEnabled.value) c.lines.push_back("HDR on");
        if (const auto gpu = byLuid.find(d.adapterLuid); gpu != byLuid.end())
            model.links.push_back({gpu->second, c.id, PcLinkKind::Display, text(d.connection)});
        model.components.push_back(std::move(c));
    }
}

void powerSupply(PcModel& model) {
    if (model.formFactor == "laptop") return;   // a laptop's power brick is outside the drawing
    PcComponent c;
    c.id = "psu";
    c.kind = PcKind::PowerSupply;
    c.title = "Power supply";
    c.status = MetricStatus::Unsupported;
    c.reason = kPsuReason;
    model.links.push_back({"psu", "board", PcLinkKind::Power, ""});
    for (const auto& part : model.components)
        if (part.kind == PcKind::Graphics && !part.integrated) model.links.push_back({"psu", part.id, PcLinkKind::Power, ""});
    model.components.push_back(std::move(c));
}

// GAME_SUMMARY_PLAN §6: a part below its rating carries the reason in amber.
void ratings(const HardwareSnapshot& s, PcModel& model) {
    const auto warn = [](PcComponent& part, const std::string& text) {
        if (part.warning.find(text) == std::string::npos) part.warning += (part.warning.empty() ? "" : ". ") + text;
    };
    const auto key = recordingGpuKey(s);
    for (const auto& check : belowRating(s, key)) {
        // A drive check names its volume: "Drive E:" or "(D:)".
        std::string volume;
        if (const auto at = check.text.find(':'); check.part == "disk" && at != std::string::npos && at > 0) volume = check.text.substr(at - 1, 2);
        for (auto& part : model.components) {
            const bool mine = (check.part == "cpu" && part.kind == PcKind::Processor) ||
                              (check.part == "memory" && part.kind == PcKind::MemorySlot && !part.empty) ||
                              (check.part == "gpu" && part.kind == PcKind::Graphics && part.usedForRecording) ||
                              (check.part == "disk" && part.kind == PcKind::Drive && !volume.empty() &&
                               std::any_of(part.lines.begin(), part.lines.end(),
                                           [&](const std::string& line) { return line.find(volume) != std::string::npos; }));
            if (mine) warn(part, check.text);
        }
    }
}

}  // namespace

const char* pcKindName(PcKind kind) {
    switch (kind) {
        case PcKind::Board: return "board";
        case PcKind::Processor: return "processor";
        case PcKind::MemorySlot: return "memory_slot";
        case PcKind::Graphics: return "graphics";
        case PcKind::Drive: return "drive";
        case PcKind::Display: return "display";
        case PcKind::PowerSupply: return "power_supply";
    }
    return "board";
}

const char* pcLinkKindName(PcLinkKind kind) {
    switch (kind) {
        case PcLinkKind::Pcie: return "pcie";
        case PcLinkKind::Memory: return "memory";
        case PcLinkKind::Sata: return "sata";
        case PcLinkKind::Usb: return "usb";
        case PcLinkKind::Display: return "display";
        case PcLinkKind::Power: return "power";
    }
    return "pcie";
}

const PcComponent* PcModel::find(const std::string& id) const {
    for (const auto& c : components)
        if (c.id == id) return &c;
    return nullptr;
}

PcModel buildPcModel(const HardwareSnapshot& snapshot, const std::optional<std::string>& gameExecutable) {
    PcModel model;
    model.formFactor = text(snapshot.formFactor);
    std::map<std::string, std::string> byLuid;
    board(snapshot, model);
    processor(snapshot, model);
    memory(snapshot, model);
    graphics(snapshot, model, byLuid);
    drives(snapshot, model, gameExecutable);
    displays(snapshot, model, byLuid);
    powerSupply(model);
    ratings(snapshot, model);
    return model;
}

void to_json(nlohmann::json& j, const PcModel& model) {
    nlohmann::json components = nlohmann::json::array();
    for (const auto& c : model.components) {
        nlohmann::json item = {{"id", c.id},           {"kind", pcKindName(c.kind)}, {"title", c.title},
                               {"lines", c.lines},     {"status", c.status},         {"usedForRecording", c.usedForRecording},
                               {"holdsGame", c.holdsGame}, {"integrated", c.integrated}, {"empty", c.empty}};
        if (!c.reason.empty()) item["reason"] = c.reason;
        if (!c.warning.empty()) item["warning"] = c.warning;
        if (!c.source.empty()) item["source"] = c.source;
        item["fans"] = c.fans ? nlohmann::json(*c.fans) : nlohmann::json(nullptr);
        components.push_back(std::move(item));
    }
    nlohmann::json links = nlohmann::json::array();
    for (const auto& l : model.links)
        links.push_back({{"from", l.from}, {"to", l.to}, {"kind", pcLinkKindName(l.kind)}, {"label", l.label}});
    j = {{"formFactor", model.formFactor}, {"components", components}, {"links", links}};
}

}  // namespace ludoris::application
