#pragma once
#include "providers.h"

namespace ludoris::inventory {

// QueryDisplayConfig for active mode and refresh (rational), IDXGIOutput6::GetDesc1 for HDR color space and owning adapter.
class DisplayProbe final : public IDisplayProbe {
public:
    Result<std::vector<DisplayInfo>> query() override;
};

// Pure: refresh rate from the rational QueryDisplayConfig reports.
Measured<double> refreshFromRational(unsigned numerator, unsigned denominator);

}  // namespace ludoris::inventory
