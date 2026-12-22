#pragma once
// Pure adapter selection over a list of enumerated adapters (the D3D/DXGI enumeration lives in the executable).
#include "domain/result.h"
#include "options.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ludoris::renderer {

inline constexpr std::uint32_t kVendorNvidia = 0x10DE;
inline constexpr std::uint32_t kVendorAmd = 0x1002;

struct AdapterInfo {
    int index = 0;  // position in IDXGIFactory1::EnumAdapters1 order
    std::string name;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint64_t luid = 0;  // (HighPart << 32) | LowPart
    bool software = false;   // DXGI_ADAPTER_FLAG_SOFTWARE (Microsoft Basic Render Driver)
    std::uint64_t dedicatedVideoMemory = 0;
};

std::string luidToHex(std::uint64_t luid);  // 16 lower-case hex digits
bool vendorMatches(VendorFilter filter, std::uint32_t vendorId);

// `preferenceOrder` lists adapter indices from most to least preferred for "any" (e.g. DXGI high-performance order);
// when empty the enumeration order is used. Software adapters are never auto-selected for `any`, only by explicit luid/index.
Result<AdapterInfo> selectAdapter(const std::vector<AdapterInfo>& adapters, const AdapterSelector& selector,
                                  const std::vector<int>& preferenceOrder = {});

}  // namespace ludoris::renderer
