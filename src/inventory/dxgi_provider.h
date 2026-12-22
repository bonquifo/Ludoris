#pragma once
#include "providers.h"

namespace ludoris::inventory {

// Production adapter provider: IDXGIFactory6 enumeration plus D3DKMT adapter-address and WDDM 2.7 caps queries.
// Software adapters are returned with their flags set (the HardwareService excludes them from the GPU list).
class DxgiAdapterProvider final : public IDxgiAdapterProvider {
public:
    Result<std::vector<DxgiAdapterInfo>> enumerate() override;
};

// Pure: formats the 64-bit user-mode driver version DXGI returns ("32.0.15.6247").
std::string formatUmdVersion(long long packed);
// Pure: true for the Microsoft Basic Render Driver identity (vendor 0x1414, device 0x8C) or its marketing name.
bool isBasicRenderDriver(unsigned vendorId, unsigned deviceId, const std::string& name);

}  // namespace ludoris::inventory
