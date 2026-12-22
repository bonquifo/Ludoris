#include "adapter_select.h"

#include <algorithm>
#include <cstdio>

namespace ludoris::renderer {

namespace {
Error notFound(std::string message, std::string detail = {}) {
    return makeError(ErrorCode::NotFound, Subsystem::Cli, std::move(message), std::move(detail));
}
}  // namespace

std::string luidToHex(std::uint64_t luid) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(luid));
    return buf;
}

bool vendorMatches(VendorFilter filter, std::uint32_t vendorId) {
    switch (filter) {
        case VendorFilter::Any: return true;
        case VendorFilter::Nvidia: return vendorId == kVendorNvidia;
        case VendorFilter::Amd: return vendorId == kVendorAmd;
    }
    return false;
}

Result<AdapterInfo> selectAdapter(const std::vector<AdapterInfo>& adapters, const AdapterSelector& sel, const std::vector<int>& preferenceOrder) {
    if (sel.luid) {
        for (const auto& a : adapters)
            if (a.luid == *sel.luid) {
                if (!vendorMatches(sel.vendor, a.vendorId)) return notFound("adapter with that LUID does not match --adapter-vendor", luidToHex(*sel.luid));
                return a;
            }
        return notFound("no adapter with that LUID", luidToHex(*sel.luid));
    }
    if (sel.index) {
        for (const auto& a : adapters)
            if (a.index == *sel.index) {
                if (!vendorMatches(sel.vendor, a.vendorId)) return notFound("adapter at that index does not match --adapter-vendor", std::to_string(*sel.index));
                return a;
            }
        return notFound("no adapter at that index", std::to_string(*sel.index));
    }
    std::vector<int> order = preferenceOrder;
    if (order.empty())
        for (const auto& a : adapters) order.push_back(a.index);
    for (const int idx : order) {
        for (const auto& a : adapters)
            if (a.index == idx && !a.software && vendorMatches(sel.vendor, a.vendorId)) return a;
    }
    return notFound(sel.vendor == VendorFilter::Any ? "no hardware adapter found" : "no adapter of the requested vendor found");
}

}  // namespace ludoris::renderer
