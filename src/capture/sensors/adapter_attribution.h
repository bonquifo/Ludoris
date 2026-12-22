#pragma once
// B3.6: which GPU adapter did the bound process actually render on? Pure logic over PDH "GPU Engine" observations
// plus the adapters the inventory knows, so every outcome can be exercised without a GPU. The decision never touches
// the OS; the sampler feeds it once per tick.
#include "../../domain/result.h"
#include "../../domain/units.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture {

// One hardware adapter as the inventory describes it. `luid` is canonical: "0x" + 16 lower-case hex digits.
struct AdapterIdentity {
    std::string adapterKey;       // "pci:0000:01:00.0" (stable) or "luid:<luid>" when the PCI address was unreadable
    std::string luid;
    std::string name;
    unsigned vendorId = 0;
    bool isNvidia = false;
};

std::string vendorName(unsigned vendorId);   // "nvidia" | "amd" | "intel" | "microsoft" | "unknown"

// ---- LUID and PDH instance-name parsing ------------------------------------------------------------------------------
// Accepts every spelling in circulation: "0x00000000_0x0001D5C7" and "luid_0x00000000_0x0001D5C7" (PDH), "0x00000000000156a2" and
// "00000000000156a2" (DXGI / the test renderer), "0x156A2". Returns the canonical form, nullopt for anything else.
std::optional<std::string> canonicalLuid(std::string_view text);
std::string formatCanonicalLuid(std::uint64_t value);
// "0x%08X_0x%08X" exactly as PDH spells it in instance names, from a canonical LUID. Empty when `luid` is not canonical.
std::string pdhLuidToken(std::string_view canonical);

// Lower-case token for metric ids: letters and digits kept, anything else becomes '_' (runs collapsed, ends trimmed).
// "3D" -> "3d", "JPEG_Decode_3" -> "jpeg_decode_3", "Legacy Overlay" -> "legacy_overlay".
std::string normalizeEngineType(std::string_view engineType);
// 3D and compute engines (including numbered compute queues) count as "the game renders / computes here".
bool isAttributionEngine(std::string_view normalizedEngineType);

// "pid_1234_luid_0x00000000_0x0001D5C7_phys_0_eng_0_engtype_3D"
struct GpuEngineInstance {
    std::uint32_t pid = 0;
    std::string luid;             // canonical
    unsigned phys = 0;
    unsigned engine = 0;
    std::string engineType;       // as PDH spells it, e.g. "3D", "Copy", "JPEG_Decode_3"
};
std::optional<GpuEngineInstance> parseGpuEngineInstance(std::string_view instanceName);

// "pid_1234_luid_0x00000000_0x0001D5C7_phys_0" (GPU Process Memory)
struct GpuProcessMemoryInstance {
    std::uint32_t pid = 0;
    std::string luid;
    unsigned phys = 0;
};
std::optional<GpuProcessMemoryInstance> parseGpuProcessMemoryInstance(std::string_view instanceName);

// "luid_0x00000000_0x0001D5C7_phys_0" (GPU Adapter Memory) -> canonical LUID
std::optional<std::string> parseGpuAdapterMemoryInstance(std::string_view instanceName);

// ---- Attribution state machine -------------------------------------------------------------------------------------------
enum class AttributionStatus { Pending, Verified, Mismatch, NotNvidia, Ambiguous };
std::string_view toString(AttributionStatus s);   // "pending" | "verified" | "mismatch" | "not_nvidia" | "ambiguous"

struct AttributionOptions {
    int minConsecutiveActiveTicks = 3;     // a LUID counts as active after this many consecutive ticks with 3D/compute use
    int reevaluateEveryTicks = 10;         // after the first decision the status is revisited this often (and at stop)
    // Active means strictly above this noise floor. Measured on the development host: a process rendering only on the integrated
    // GPU still shows 0.02-0.05 % of 3D time on the idle RTX 5090 (device enumeration), while real rendering is tens of percent.
    double activeThresholdPercent = 0.5;
};

// Summed utilization of one engine type on one adapter for the bound process in one tick (already measured: Ok only).
struct EngineActivity {
    std::string luid;                      // canonical
    std::string engineType;                // normalizeEngineType() form
    double percent = 0;
};

struct AttributionUpdate {
    AttributionStatus status = AttributionStatus::Pending;
    nlohmann::json evidence = nlohmann::json::object();
};

class AdapterAttribution {
public:
    AdapterAttribution(std::vector<AdapterIdentity> adapters, std::string selectedAdapterKey, AttributionOptions options = {});

    // One tick of observations for the bound process. Returns an update when the decision changes.
    std::optional<AttributionUpdate> observe(ElapsedNs at, const std::vector<EngineActivity>& engines);
    // Final evaluation at stop. Always returns the evidence (the status may be unchanged); with no confirmed adapter it also
    // considers adapters that were active for fewer than the required consecutive ticks.
    AttributionUpdate finalize(ElapsedNs at);

    AttributionStatus status() const { return status_; }
    int ticksObserved() const { return ticks_; }

private:
    struct EngineStats {
        double peak = 0;
        double sum = 0;
        int ticksActive = 0;
    };
    struct LuidStats {
        int ticksActive = 0;           // ticks with 3D/compute use
        int streak = 0;
        int maxStreak = 0;
        std::map<std::string, EngineStats> engines;
    };
    struct Decision {
        AttributionStatus status = AttributionStatus::Pending;
        std::string reason;
    };

    Decision evaluate(bool final) const;
    const AdapterIdentity* findAdapter(const std::string& luid) const;
    const AdapterIdentity* selectedAdapter() const;
    nlohmann::json buildEvidence(const Decision& d, ElapsedNs at, bool final) const;

    std::vector<AdapterIdentity> adapters_;
    std::string selectedKey_;
    AttributionOptions options_;
    std::map<std::string, LuidStats> luids_;
    AttributionStatus status_ = AttributionStatus::Pending;
    int ticks_ = 0;
    int decidedAtTick_ = -1;           // tick index of the first decision, -1 while pending
};

}  // namespace ludoris::capture
