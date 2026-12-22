#include "nvml_status.h"

namespace ludoris::inventory::nvml {

MetricStatus statusFromNvml(nvmlReturn_t ret) {
    switch (ret) {
        case NVML_SUCCESS: return MetricStatus::Ok;
        case NVML_ERROR_NOT_SUPPORTED: return MetricStatus::Unsupported;
        case NVML_ERROR_NO_PERMISSION: return MetricStatus::Denied;
        case NVML_ERROR_GPU_IS_LOST: return MetricStatus::Lost;
        default: return MetricStatus::Invalid;
    }
}

std::string nvmlReturnName(nvmlReturn_t ret) {
    switch (ret) {
        case NVML_SUCCESS: return "NVML_SUCCESS";
        case NVML_ERROR_UNINITIALIZED: return "NVML_ERROR_UNINITIALIZED";
        case NVML_ERROR_INVALID_ARGUMENT: return "NVML_ERROR_INVALID_ARGUMENT";
        case NVML_ERROR_NOT_SUPPORTED: return "NVML_ERROR_NOT_SUPPORTED";
        case NVML_ERROR_NO_PERMISSION: return "NVML_ERROR_NO_PERMISSION";
        case NVML_ERROR_ALREADY_INITIALIZED: return "NVML_ERROR_ALREADY_INITIALIZED";
        case NVML_ERROR_NOT_FOUND: return "NVML_ERROR_NOT_FOUND";
        case NVML_ERROR_INSUFFICIENT_SIZE: return "NVML_ERROR_INSUFFICIENT_SIZE";
        case NVML_ERROR_INSUFFICIENT_POWER: return "NVML_ERROR_INSUFFICIENT_POWER";
        case NVML_ERROR_DRIVER_NOT_LOADED: return "NVML_ERROR_DRIVER_NOT_LOADED";
        case NVML_ERROR_TIMEOUT: return "NVML_ERROR_TIMEOUT";
        case NVML_ERROR_IRQ_ISSUE: return "NVML_ERROR_IRQ_ISSUE";
        case NVML_ERROR_LIBRARY_NOT_FOUND: return "NVML_ERROR_LIBRARY_NOT_FOUND";
        case NVML_ERROR_FUNCTION_NOT_FOUND: return "NVML_ERROR_FUNCTION_NOT_FOUND";
        case NVML_ERROR_CORRUPTED_INFOROM: return "NVML_ERROR_CORRUPTED_INFOROM";
        case NVML_ERROR_GPU_IS_LOST: return "NVML_ERROR_GPU_IS_LOST";
        case NVML_ERROR_RESET_REQUIRED: return "NVML_ERROR_RESET_REQUIRED";
        case NVML_ERROR_OPERATING_SYSTEM: return "NVML_ERROR_OPERATING_SYSTEM";
        case NVML_ERROR_LIB_RM_VERSION_MISMATCH: return "NVML_ERROR_LIB_RM_VERSION_MISMATCH";
        case NVML_ERROR_IN_USE: return "NVML_ERROR_IN_USE";
        case NVML_ERROR_MEMORY: return "NVML_ERROR_MEMORY";
        case NVML_ERROR_NO_DATA: return "NVML_ERROR_NO_DATA";
        case NVML_ERROR_VGPU_ECC_NOT_SUPPORTED: return "NVML_ERROR_VGPU_ECC_NOT_SUPPORTED";
        case NVML_ERROR_INSUFFICIENT_RESOURCES: return "NVML_ERROR_INSUFFICIENT_RESOURCES";
        case NVML_ERROR_FREQ_NOT_SUPPORTED: return "NVML_ERROR_FREQ_NOT_SUPPORTED";
        case NVML_ERROR_ARGUMENT_VERSION_MISMATCH: return "NVML_ERROR_ARGUMENT_VERSION_MISMATCH";
        case NVML_ERROR_DEPRECATED: return "NVML_ERROR_DEPRECATED";
        case NVML_ERROR_NOT_READY: return "NVML_ERROR_NOT_READY";
        case NVML_ERROR_GPU_NOT_FOUND: return "NVML_ERROR_GPU_NOT_FOUND";
        case NVML_ERROR_INVALID_STATE: return "NVML_ERROR_INVALID_STATE";
        case NVML_ERROR_UNKNOWN: return "NVML_ERROR_UNKNOWN";
        default: return "NVML_ERROR_" + std::to_string(ret);
    }
}

std::string nvmlFailureReason(std::string_view what, nvmlReturn_t ret) {
    std::string out(what);
    out += ": ";
    out += nvmlReturnName(ret);
    return out;
}

std::string describeClockEventReasons(unsigned long long mask) {
    if (mask == 0) return "none";
    struct Bit {
        unsigned long long bit;
        const char* name;
    };
    static constexpr Bit kBits[] = {
        {nvmlClocksEventReasonGpuIdle, "gpu_idle"},
        {nvmlClocksEventReasonApplicationsClocksSetting, "applications_clocks_setting"},
        {nvmlClocksEventReasonSwPowerCap, "sw_power_cap"},
        {nvmlClocksEventReasonHwSlowdown, "hw_slowdown"},
        {nvmlClocksEventReasonSyncBoost, "sync_boost"},
        {nvmlClocksEventReasonSwThermalSlowdown, "sw_thermal_slowdown"},
        {nvmlClocksEventReasonHwThermalSlowdown, "hw_thermal_slowdown"},
        {nvmlClocksEventReasonHwPowerBrakeSlowdown, "hw_power_brake_slowdown"},
        {nvmlClocksEventReasonDisplayClockSetting, "display_clock_setting"},
    };
    std::string out;
    unsigned long long known = 0;
    for (const auto& b : kBits) {
        known |= b.bit;
        if (mask & b.bit) {
            if (!out.empty()) out += ", ";
            out += b.name;
        }
    }
    if (mask & ~known) {
        if (!out.empty()) out += ", ";
        out += "unrecognized_bits";
    }
    return out;
}

}  // namespace ludoris::inventory::nvml
