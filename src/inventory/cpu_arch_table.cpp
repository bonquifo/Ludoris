#include "cpu_arch_table.h"

#include <array>

namespace ludoris::inventory {

namespace {
struct Entry {
    std::string_view vendor;
    int family;
    int firstModel;
    int lastModel;
    std::string_view name;
};

constexpr std::string_view kAmd = "AuthenticAMD";
constexpr std::string_view kIntel = "GenuineIntel";

constexpr std::array kTable = {
    // AMD Zen family 17h
    Entry{kAmd, 0x17, 0x01, 0x01, "Zen (Summit Ridge)"},
    Entry{kAmd, 0x17, 0x08, 0x08, "Zen+ (Pinnacle Ridge)"},
    Entry{kAmd, 0x17, 0x11, 0x11, "Zen (Raven Ridge)"},
    Entry{kAmd, 0x17, 0x18, 0x18, "Zen+ (Picasso)"},
    Entry{kAmd, 0x17, 0x31, 0x31, "Zen 2 (Rome)"},
    Entry{kAmd, 0x17, 0x60, 0x6F, "Zen 2 (Renoir)"},
    Entry{kAmd, 0x17, 0x71, 0x71, "Zen 2 (Matisse)"},
    // AMD Zen family 19h
    Entry{kAmd, 0x19, 0x01, 0x01, "Zen 3 (Milan)"},
    Entry{kAmd, 0x19, 0x10, 0x1F, "Zen 4 (Genoa)"},
    Entry{kAmd, 0x19, 0x21, 0x21, "Zen 3 (Vermeer)"},
    Entry{kAmd, 0x19, 0x40, 0x4F, "Zen 3+ (Rembrandt)"},
    Entry{kAmd, 0x19, 0x50, 0x5F, "Zen 3 (Cezanne)"},
    Entry{kAmd, 0x19, 0x60, 0x6F, "Zen 4 (Raphael)"},
    Entry{kAmd, 0x19, 0x70, 0x7F, "Zen 4 (Phoenix)"},
    // AMD Zen 5 family 1Ah
    Entry{kAmd, 0x1A, 0x00, 0x0F, "Zen 5 (Turin)"},
    Entry{kAmd, 0x1A, 0x10, 0x1F, "Zen 5c (Turin Dense)"},
    Entry{kAmd, 0x1A, 0x20, 0x2F, "Zen 5 (Strix Point)"},
    Entry{kAmd, 0x1A, 0x40, 0x4F, "Zen 5 (Granite Ridge)"},
    // Intel family 6 (only models whose name does not depend on stepping)
    Entry{kIntel, 6, 0x2A, 0x2A, "Sandy Bridge"},
    Entry{kIntel, 6, 0x2D, 0x2D, "Sandy Bridge-E"},
    Entry{kIntel, 6, 0x3A, 0x3A, "Ivy Bridge"},
    Entry{kIntel, 6, 0x3C, 0x3C, "Haswell"},
    Entry{kIntel, 6, 0x45, 0x46, "Haswell"},
    Entry{kIntel, 6, 0x3D, 0x3D, "Broadwell"},
    Entry{kIntel, 6, 0x47, 0x47, "Broadwell"},
    Entry{kIntel, 6, 0x4E, 0x4E, "Skylake"},
    Entry{kIntel, 6, 0x5E, 0x5E, "Skylake"},
    Entry{kIntel, 6, 0x55, 0x55, "Skylake-X / Cascade Lake"},
    Entry{kIntel, 6, 0x7D, 0x7E, "Ice Lake"},
    Entry{kIntel, 6, 0x8C, 0x8D, "Tiger Lake"},
    Entry{kIntel, 6, 0x8F, 0x8F, "Sapphire Rapids"},
    Entry{kIntel, 6, 0xA7, 0xA7, "Rocket Lake"},
    Entry{kIntel, 6, 0x97, 0x97, "Alder Lake"},
    Entry{kIntel, 6, 0x9A, 0x9A, "Alder Lake"},
    Entry{kIntel, 6, 0xB7, 0xB7, "Raptor Lake"},
    Entry{kIntel, 6, 0xBA, 0xBA, "Raptor Lake"},
    Entry{kIntel, 6, 0xBF, 0xBF, "Raptor Lake"},
    Entry{kIntel, 6, 0xAA, 0xAA, "Meteor Lake"},
    Entry{kIntel, 6, 0xAC, 0xAC, "Meteor Lake"},
    Entry{kIntel, 6, 0xBD, 0xBD, "Lunar Lake"},
    Entry{kIntel, 6, 0xC5, 0xC6, "Arrow Lake"},
};
}  // namespace

std::optional<std::string> lookupMicroarchitecture(std::string_view vendor, int family, int model) {
    for (const auto& e : kTable) {
        if (e.vendor == vendor && e.family == family && model >= e.firstModel && model <= e.lastModel)
            return std::string(e.name);
    }
    return std::nullopt;
}

}  // namespace ludoris::inventory
