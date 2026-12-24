#include "capability_registry.h"

#include <array>

namespace ludoris::inventory {

namespace {
constexpr std::array kCatalog = {
    CapabilityText{"adapter.nvidia_present", "NVIDIA graphics adapter",
                   "Ludoris found at least one NVIDIA graphics adapter. GPU sensors (NVML) and board-level readings are only available for NVIDIA cards.",
                   "Install the NVIDIA display driver for your card and make sure the card is enabled in Device Manager. Ludoris reads NVIDIA data only; AMD and Intel adapters are listed but not sampled."},
    CapabilityText{"nvml.loaded", "NVIDIA Management Library (NVML)",
                   "NVML is the NVIDIA driver's own read-only interface for temperature, clocks, power and memory. Ludoris loads it only from the system driver location and only when it carries an NVIDIA signature.",
                   "Install or repair the NVIDIA display driver (it installs nvml.dll into the Windows system folder). If the file is present but refused, reinstall the driver from NVIDIA; Ludoris never loads an unsigned or differently signed copy."},
    CapabilityText{"nvml.utilization", "GPU utilization",
                   "Board-level GPU and memory-controller utilization sampled by NVML. It is not specific to one game.",
                   "Update the NVIDIA driver. Some driver and GPU combinations do not report utilization; Ludoris then shows the value as unavailable instead of guessing."},
    CapabilityText{"nvml.memory", "GPU memory use",
                   "Total and used dedicated video memory for the whole card, as NVML reports it. It is not a per-game number.",
                   "Update the NVIDIA driver. If the driver reports 'no permission', that is a driver policy and Ludoris does not work around it."},
    CapabilityText{"nvml.clocks", "GPU clocks",
                   "Graphics, SM and memory clock frequencies sampled by NVML.",
                   "Update the NVIDIA driver; clock queries are driver and GPU dependent."},
    CapabilityText{"nvml.temperature", "GPU temperature",
                   "GPU core temperature in degrees Celsius sampled by NVML.",
                   "Update the NVIDIA driver; temperature reporting depends on the GPU and driver."},
    CapabilityText{"nvml.power", "GPU power draw",
                   "Board power draw in milliwatts sampled by NVML. Not every GPU reports it.",
                   "Update the NVIDIA driver. Some GPUs do not expose power telemetry at all; that cannot be changed from Ludoris."},
    CapabilityText{"nvml.clock_event_reasons", "Clock event (throttle) reasons",
                   "The reasons NVML says the GPU clocks are currently limited, such as a power cap or a thermal slowdown.",
                   "Update the NVIDIA driver; older drivers expose only the legacy 'throttle reasons' name and some expose neither."},
    CapabilityText{"nvml.pcie_link", "GPU PCIe link",
                   "Current and maximum PCIe generation and width of the graphics card. The current link can drop at idle to save power.",
                   "Update the NVIDIA driver. Ludoris reports the negotiated link as it is; it does not change power or link settings."},
    CapabilityText{"nvml.pcie_throughput", "GPU PCIe throughput",
                   "Device-level PCIe transmit and receive throughput from NVML. It does not describe what a game transfers.",
                   "Update the NVIDIA driver; this counter is not available on every GPU."},
    CapabilityText{"nvml.process_memory", "Per-process GPU memory (NVML)",
                   "Whether NVML reports how much GPU memory each process uses. On Windows display drivers (WDDM) it commonly does not.",
                   "No action is needed. When NVML cannot report it, Ludoris shows per-game video memory only if the Windows GPU counters provide it, labeled as reported by the operating system."},
    CapabilityText{"pdh.gpu_engine", "Windows GPU engine counters",
                   "The Windows 'GPU Engine' performance counters, used for per-process GPU engine utilization. Microsoft does not document these counters, so Ludoris proves they exist on this PC before relying on them.",
                   "Use a WDDM 2.0 or newer graphics driver and an up-to-date Windows 11. If the performance counter set is damaged, repairing Windows with the built-in 'lodctr /R' tool is a supported fix."},
    CapabilityText{"pdh.gpu_process_memory", "Windows per-process GPU memory counters",
                   "The Windows 'GPU Process Memory' performance counters, which report per-process dedicated and shared GPU memory as the operating system sees it.",
                   "Use a WDDM 2.0 or newer graphics driver and an up-to-date Windows 11. These counters are operating-system reported and are labeled that way."},
    CapabilityText{"pdh.physical_disk", "Windows physical disk counters",
                   "The Windows 'PhysicalDisk' performance counters used for storage throughput, latency and queue length of the disk a game is installed on.",
                   "Make sure the Performance Counter DLLs are not disabled. Repairing the counter registry with the built-in 'lodctr /R' tool is a supported fix."},
    CapabilityText{"smbios.memory_devices", "Memory module details",
                   "Per-module size, speed, type and part number read from the firmware's SMBIOS table. Serial numbers are never read.",
                   "Nothing to do on most PCs. Some virtual machines and unusual firmware do not publish memory module records; Ludoris then reports module details as unavailable."},
    CapabilityText{"storage.link_info", "Storage device PCIe link",
                   "The negotiated and maximum PCIe link of the NVMe drive that holds the game, read from Windows device properties.",
                   "Nothing to do for NVMe drives that are attached directly. SATA, USB, RAID and Storage Spaces volumes have no single PCIe link, and Ludoris says so instead of guessing."},
    CapabilityText{"etw.realtime_rights", "Real-time tracing rights",
                   "Whether this process may start a real-time Windows event trace, which frame capture with PresentMon needs. That requires membership in the 'Performance Log Users' group or an elevated process.",
                   "Ask an administrator to add your account to the 'Performance Log Users' group (then sign out and back in), or start Ludoris as administrator for that session. Ludoris never changes group membership or elevates itself."},
    CapabilityText{"frames.presentmon", "Frame timing capture (PresentMon)",
                   "Frame timing capture uses the PresentMon console application shipped with Ludoris. Ludoris checks that the file is present, matches the pinned SHA-256 and carries Intel's signature, and that this process has the tracing rights capture needs. It does not run PresentMon to check.",
                   "Re-extract or reinstall Ludoris so the collectors folder contains the original PresentMon file. If only the tracing rights are missing, see the 'Real-time tracing rights' entry."},
    CapabilityText{"etw.detailed_kernel", "Detailed kernel trace",
                   "The optional detailed trace (scheduling, I/O and page-fault events) needs the system kernel logger, which Windows allows only for elevated processes.",
                   "Only needed for the optional detailed trace. Start Ludoris as administrator for that run if you want it; the normal capture does not need it."},
    CapabilityText{"etw.cpu_sampling", "CPU sampling trace",
                   "CPU sampling with stacks needs the 'Profile system performance' privilege (SeSystemProfilePrivilege) in the process token.",
                   "Only needed for the optional detailed trace. An administrator can grant the privilege through local security policy; Ludoris never grants it itself."},
    CapabilityText{"deep.ghidra", "Deep executable analysis (Ghidra)",
                   "Optional deep analysis of a game executable uses Ghidra: the copy that comes with Ludoris, or one you choose. Ludoris only checks that the headless launcher exists and never runs it during probing.",
                   "Extract Ludoris again so the collectors folder contains Ghidra, or choose your own Ghidra folder in the Ludoris settings."},
};
}  // namespace

std::span<const CapabilityText> capabilityCatalog() { return kCatalog; }

const CapabilityText* findCapabilityText(std::string_view id) {
    for (const auto& t : kCatalog)
        if (t.id == id) return &t;
    return nullptr;
}

void CapabilityRegistry::set(Capability c) {
    for (auto& existing : items_) {
        if (existing.id == c.id) {
            existing = std::move(c);
            return;
        }
    }
    items_.push_back(std::move(c));
}

const Capability* CapabilityRegistry::find(std::string_view id) const {
    for (const auto& c : items_)
        if (c.id == id) return &c;
    return nullptr;
}

std::map<std::string, MetricStatus> CapabilityRegistry::statuses() const {
    std::map<std::string, MetricStatus> out;
    for (const auto& c : items_) out[c.id] = c.status;
    return out;
}

void to_json(nlohmann::json& j, const Capability& c) {
    j = nlohmann::json{{"id", c.id}, {"status", c.status}, {"reason", c.reason}, {"remediation", c.remediation}, {"probedAtUtc", c.probedAtUtc}};
}

void to_json(nlohmann::json& j, const CapabilityExplanation& e) {
    j = nlohmann::json{{"id", e.id},         {"title", e.title},       {"meaning", e.meaning},
                       {"status", e.status}, {"reason", e.reason},     {"remediation", e.remediation},
                       {"probedAtUtc", e.probedAtUtc}};
}

}  // namespace ludoris::inventory
