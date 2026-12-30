#pragma once
// "My hardware" (screen 05): an on-demand snapshot as four cards. Nothing here polls, and a value the machine does not
// report is a dash or "Unknown".
#include "../domain/dto/hardware.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct HardwareCard {
    std::string icon;
    std::string kind;          // "GRAPHICS CARD"
    std::string title;
    std::string tag;           // "Selected", "Detected", "Not found", "Choose one"
    bool highlight = false;    // lime tag
    std::vector<std::pair<std::string, std::string>> rows;
};

struct AdapterChoice {
    std::string key;           // stable PCI-address key
    std::string name;
    bool selected = false;
};

struct HardwareView {
    std::string subtitle;
    std::vector<HardwareCard> cards;            // graphics, processor, memory, storage
    std::vector<AdapterChoice> nvidiaAdapters;  // a choice is offered when there are several
    std::string otherAdapters;                  // graphics adapters Ludoris does not record from; empty when none
};

// One cache size as "2 x 32 MB" when there are several; video memory with "usable" when rounding would hide the
// difference from the figure on the box. A dash when not reported.
std::string cacheText(const Measured<std::int64_t>& size);
std::string videoMemoryText(const Measured<std::int64_t>& size);

// `preferredAdapter` is the player's stored choice. `forGame` says the snapshot mapped only that game's volume.
HardwareView buildHardwareView(const HardwareSnapshot& snapshot, const std::optional<std::string>& preferredAdapter,
                               bool forGame);

}  // namespace ludoris::application
