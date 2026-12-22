#pragma once
#include "providers.h"

namespace ludoris::inventory {

// RtlGetVersion build + UBR, DisplayVersion, and the HwSchMode registry value (hardware-accelerated GPU scheduling).
class OsProbe final : public IOsProbe {
public:
    Result<OsInfo> query() override;
};

// Pure: interprets a HwSchMode registry value (1 = off, 2 = on). nullopt = value absent.
Measured<std::string> interpretHwSchMode(std::optional<unsigned> value);

}  // namespace ludoris::inventory
