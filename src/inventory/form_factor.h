#pragma once
// Desktop or laptop, from the SMBIOS chassis type (structure type 3) and whether the system has a battery. A desktop and
// a laptop part of the same name are different hardware, so comparisons need this.
#include "providers.h"

#include <cstdint>
#include <optional>

namespace ludoris::inventory {

// GetSystemPowerStatus. A UPS can appear as a battery, which is why the chassis type wins when the firmware names one.
class SystemPowerProbe final : public IPowerProbe {
public:
    Measured<bool> batteryPresent() override;
};

// Pure. "desktop" or "laptop"; no value when the firmware and the battery do not settle it.
Measured<std::string> formFactorFrom(std::optional<std::uint8_t> chassisType, const Measured<bool>& battery);

}  // namespace ludoris::inventory
