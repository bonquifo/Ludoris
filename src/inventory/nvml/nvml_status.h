#pragma once
// Pure mapping from NVML return codes to Ludoris metric statuses. No NVML library needed.
#include "../../domain/measured.h"
#include "nvml_api.h"

#include <string>
#include <string_view>

namespace ludoris::inventory::nvml {

// NVML_ERROR_NOT_SUPPORTED -> Unsupported; NO_PERMISSION -> Denied; GPU_IS_LOST -> Lost; everything else that is not
// success -> Invalid. NVML_SUCCESS maps to Ok.
MetricStatus statusFromNvml(nvmlReturn_t ret);

// Symbolic name for logs and reasons, e.g. "NVML_ERROR_NOT_SUPPORTED"; "NVML_ERROR_<n>" for unknown codes.
std::string nvmlReturnName(nvmlReturn_t ret);

// "<what>: NVML_ERROR_NOT_SUPPORTED" style reason text for a non-success return.
std::string nvmlFailureReason(std::string_view what, nvmlReturn_t ret);

// Decodes a clock-event-reason bitmask into names, e.g. "sw_power_cap, hw_thermal_slowdown"; "none" for 0.
std::string describeClockEventReasons(unsigned long long mask);

}  // namespace ludoris::inventory::nvml
