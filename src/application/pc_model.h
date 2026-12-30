#pragma once
// The parts of one PC and how they are connected, from a hardware snapshot: what the drawing shows. Only what the
// snapshot says; a part Windows does not report is listed as unsupported with the reason.
#include "../domain/dto/hardware.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::application {

enum class PcKind { Board, Processor, MemorySlot, Graphics, Drive, Display, PowerSupply };
enum class PcLinkKind { Pcie, Memory, Sata, Usb, Display, Power };
const char* pcKindName(PcKind kind);
const char* pcLinkKindName(PcLinkKind kind);

struct PcComponent {
    std::string id;                        // "cpu", "gpu0", "mem1", "drive0", "display0"
    PcKind kind = PcKind::Board;
    std::string title;
    std::vector<std::string> lines;        // what is known, one fact a line
    MetricStatus status = MetricStatus::Ok;
    std::string reason;                    // why something is missing
    std::string source;                    // where the facts come from
    bool usedForRecording = false;
    bool holdsGame = false;
    bool integrated = false;               // built into the processor
    bool empty = false;                    // an empty slot
    std::optional<int> fans;               // graphics cards, when reported
    std::string warning;                   // something worth attention, such as fewer lanes than the card can use
};

struct PcLink {
    std::string from;
    std::string to;
    PcLinkKind kind = PcLinkKind::Pcie;
    std::string label;                     // as measured, e.g. "PCIe 5.0 x16" or "DisplayPort"; empty when unknown
};

struct PcModel {
    std::string formFactor;                // desktop | laptop | "" when unknown
    std::vector<PcComponent> components;
    std::vector<PcLink> links;

    const PcComponent* find(const std::string& id) const;
};

// `gameExecutable`: marks the drive holding it.
PcModel buildPcModel(const HardwareSnapshot& snapshot, const std::optional<std::string>& gameExecutable = {});

void to_json(nlohmann::json& j, const PcModel& model);

}  // namespace ludoris::application
