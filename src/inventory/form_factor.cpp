#include "form_factor.h"

#include <windows.h>

namespace ludoris::inventory {

Measured<bool> SystemPowerProbe::batteryPresent() {
    const SourceRef source{"win32.GetSystemPowerStatus", "", "system"};
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status))
        return Measured<bool>::missing(MetricStatus::NotCollected, "the power status query failed", source);
    if (status.BatteryFlag == 255) return Measured<bool>::missing(MetricStatus::NotCollected, "Windows does not know the battery state", source);
    return Measured<bool>::ok((status.BatteryFlag & 128) == 0, source);   // 128 = no system battery
}

Measured<std::string> formFactorFrom(std::optional<std::uint8_t> chassisType, const Measured<bool>& battery) {
    const SourceRef source{"smbios.type3+battery", "", "system"};
    if (chassisType) {
        switch (*chassisType) {
            // Desktop, low profile, pizza box, mini tower, tower, all-in-one, space-saving, lunch box, server, rack,
            // sealed case, mini PC, stick PC.
            case 3: case 4: case 5: case 6: case 7: case 13: case 15: case 16: case 17: case 23: case 24: case 35: case 36:
                return Measured<std::string>::ok("desktop", source);
            // Portable, laptop, notebook, hand held, sub notebook, tablet, convertible, detachable.
            case 8: case 9: case 10: case 11: case 14: case 30: case 31: case 32:
                return Measured<std::string>::ok("laptop", source);
            default:
                break;
        }
    }
    if (!battery.hasValue())
        return Measured<std::string>::missing(MetricStatus::NotCollected, "the firmware names no chassis type and the battery state is unknown", source);
    if (*battery.value)
        return Measured<std::string>::missing(MetricStatus::Ambiguous, "a battery is present (laptop or UPS) and the firmware names no chassis type", source);
    Measured<std::string> desktop = Measured<std::string>::ok("desktop", source);
    desktop.reason = "no battery; the firmware names no chassis type";
    return desktop;
}

}  // namespace ludoris::inventory
