#pragma once
/*
 * NVML declarations used by Ludoris.
 *
 * Provenance: these prototypes, structures and enumerations were transcribed by hand from NVIDIA's public NVML API
 * reference (https://docs.nvidia.com/deploy/nvml-api/) and cross-checked against the exports of the NVML library
 * shipped with the installed NVIDIA display driver. The CUDA toolkit header nvml.h is not copied or vendored.
 * Only the symbols Ludoris calls are declared. Ludoris resolves them at run time with GetProcAddress, so no NVIDIA
 * import library is linked and the NVML library is never redistributed.
 *
 * The NVIDIA header notice below is reproduced because the declarations follow NVIDIA's API definitions
 * (see docs/THIRD_PARTY.md):
 *
 * Copyright 1993-2025 NVIDIA Corporation.  All rights reserved.
 *
 * NOTICE TO USER:
 *
 * This source code is subject to NVIDIA ownership rights under U.S. and international Copyright laws.  Users and
 * possessors of this source code are hereby granted a nonexclusive, royalty-free license to use this code in
 * individual and commercial software.
 *
 * NVIDIA MAKES NO REPRESENTATION ABOUT THE SUITABILITY OF THIS SOURCE CODE FOR ANY PURPOSE. IT IS PROVIDED "AS IS"
 * WITHOUT EXPRESS OR IMPLIED WARRANTY OF ANY KIND.  NVIDIA DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOURCE CODE,
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY, NONINFRINGEMENT, AND FITNESS FOR A PARTICULAR PURPOSE. IN NO
 * EVENT SHALL NVIDIA BE LIABLE FOR ANY SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL DAMAGES, OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOURCE CODE.
 *
 * U.S. Government End Users.  This source code is a "commercial item" as that term is defined at 48 C.F.R. 2.101
 * (OCT 1995), consisting of "commercial computer software" and "commercial computer software documentation" as such
 * terms are used in 48 C.F.R. 12.212 (SEPT 1995) and is provided to the U.S. Government only as a commercial end
 * item.  Consistent with 48 C.F.R.12.212 and 48 C.F.R. 227.7202-1 through 227.7202-4 (JUNE 1995), all U.S.
 * Government End Users acquire the source code with only those rights set forth herein.
 *
 * Any use of this source code in individual and commercial software must include, in the user documentation and
 * internal comments to the code, the above Disclaimer and U.S. Government End Users Notice.
 */

#include <cstdint>

namespace ludoris::inventory::nvml {

// ---- Return codes (nvmlReturn_t) -----------------------------------------------------------------------------------
using nvmlReturn_t = int;
inline constexpr nvmlReturn_t NVML_SUCCESS = 0;
inline constexpr nvmlReturn_t NVML_ERROR_UNINITIALIZED = 1;
inline constexpr nvmlReturn_t NVML_ERROR_INVALID_ARGUMENT = 2;
inline constexpr nvmlReturn_t NVML_ERROR_NOT_SUPPORTED = 3;
inline constexpr nvmlReturn_t NVML_ERROR_NO_PERMISSION = 4;
inline constexpr nvmlReturn_t NVML_ERROR_ALREADY_INITIALIZED = 5;
inline constexpr nvmlReturn_t NVML_ERROR_NOT_FOUND = 6;
inline constexpr nvmlReturn_t NVML_ERROR_INSUFFICIENT_SIZE = 7;
inline constexpr nvmlReturn_t NVML_ERROR_INSUFFICIENT_POWER = 8;
inline constexpr nvmlReturn_t NVML_ERROR_DRIVER_NOT_LOADED = 9;
inline constexpr nvmlReturn_t NVML_ERROR_TIMEOUT = 10;
inline constexpr nvmlReturn_t NVML_ERROR_IRQ_ISSUE = 11;
inline constexpr nvmlReturn_t NVML_ERROR_LIBRARY_NOT_FOUND = 12;
inline constexpr nvmlReturn_t NVML_ERROR_FUNCTION_NOT_FOUND = 13;
inline constexpr nvmlReturn_t NVML_ERROR_CORRUPTED_INFOROM = 14;
inline constexpr nvmlReturn_t NVML_ERROR_GPU_IS_LOST = 15;
inline constexpr nvmlReturn_t NVML_ERROR_RESET_REQUIRED = 16;
inline constexpr nvmlReturn_t NVML_ERROR_OPERATING_SYSTEM = 17;
inline constexpr nvmlReturn_t NVML_ERROR_LIB_RM_VERSION_MISMATCH = 18;
inline constexpr nvmlReturn_t NVML_ERROR_IN_USE = 19;
inline constexpr nvmlReturn_t NVML_ERROR_MEMORY = 20;
inline constexpr nvmlReturn_t NVML_ERROR_NO_DATA = 21;
inline constexpr nvmlReturn_t NVML_ERROR_VGPU_ECC_NOT_SUPPORTED = 22;
inline constexpr nvmlReturn_t NVML_ERROR_INSUFFICIENT_RESOURCES = 23;
inline constexpr nvmlReturn_t NVML_ERROR_FREQ_NOT_SUPPORTED = 24;
inline constexpr nvmlReturn_t NVML_ERROR_ARGUMENT_VERSION_MISMATCH = 25;
inline constexpr nvmlReturn_t NVML_ERROR_DEPRECATED = 26;
inline constexpr nvmlReturn_t NVML_ERROR_NOT_READY = 27;
inline constexpr nvmlReturn_t NVML_ERROR_GPU_NOT_FOUND = 28;
inline constexpr nvmlReturn_t NVML_ERROR_INVALID_STATE = 29;
inline constexpr nvmlReturn_t NVML_ERROR_UNKNOWN = 999;

// ---- Handles, enumerations, structures ------------------------------------------------------------------------------
struct nvmlDevice_st;
using nvmlDevice_t = nvmlDevice_st*;

inline constexpr unsigned NVML_DEVICE_NAME_V2_BUFFER_SIZE = 96;
inline constexpr unsigned NVML_DEVICE_UUID_V2_BUFFER_SIZE = 96;
inline constexpr unsigned NVML_DEVICE_PCI_BUS_ID_BUFFER_SIZE = 32;
inline constexpr unsigned NVML_DEVICE_PCI_BUS_ID_BUFFER_V2_SIZE = 16;
inline constexpr unsigned NVML_SYSTEM_DRIVER_VERSION_BUFFER_SIZE = 80;
inline constexpr unsigned NVML_SYSTEM_NVML_VERSION_BUFFER_SIZE = 80;

using nvmlClockType_t = int;
inline constexpr nvmlClockType_t NVML_CLOCK_GRAPHICS = 0;
inline constexpr nvmlClockType_t NVML_CLOCK_SM = 1;
inline constexpr nvmlClockType_t NVML_CLOCK_MEM = 2;

using nvmlTemperatureSensors_t = int;
inline constexpr nvmlTemperatureSensors_t NVML_TEMPERATURE_GPU = 0;

using nvmlPcieUtilCounter_t = int;
inline constexpr nvmlPcieUtilCounter_t NVML_PCIE_UTIL_TX_BYTES = 0;
inline constexpr nvmlPcieUtilCounter_t NVML_PCIE_UTIL_RX_BYTES = 1;

struct nvmlUtilization_t {
    unsigned int gpu;     // percent of time over the past sample period during which a kernel was executing
    unsigned int memory;  // percent of time during which device memory was being read or written
};

struct nvmlMemory_t {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

struct nvmlMemory_v2_t {
    unsigned int version;  // must be nvmlMemory_v2 below
    unsigned long long total;
    unsigned long long reserved;
    unsigned long long free;
    unsigned long long used;
};
inline constexpr unsigned int nvmlMemory_v2 = static_cast<unsigned int>(sizeof(nvmlMemory_v2_t)) | (2u << 24);

struct nvmlBAR1Memory_t {
    unsigned long long bar1Total;
    unsigned long long bar1Free;
    unsigned long long bar1Used;
};

struct nvmlTemperature_t {
    unsigned int version;  // must be nvmlTemperature_v1 below
    nvmlTemperatureSensors_t sensorType;
    int temperature;       // degrees Celsius
};
inline constexpr unsigned int nvmlTemperature_v1 = static_cast<unsigned int>(sizeof(nvmlTemperature_t)) | (1u << 24);

struct nvmlPciInfo_t {
    char busIdLegacy[NVML_DEVICE_PCI_BUS_ID_BUFFER_V2_SIZE];
    unsigned int domain;
    unsigned int bus;
    unsigned int device;
    unsigned int pciDeviceId;     // (device id << 16) | vendor id
    unsigned int pciSubSystemId;  // (subsystem device id << 16) | subsystem vendor id
    char busId[NVML_DEVICE_PCI_BUS_ID_BUFFER_SIZE];
};

struct nvmlProcessInfo_t {
    unsigned int pid;
    unsigned long long usedGpuMemory;  // NVML_VALUE_NOT_AVAILABLE when the platform does not report it (e.g. WDDM)
    unsigned int gpuInstanceId;
    unsigned int computeInstanceId;
};
inline constexpr unsigned long long NVML_VALUE_NOT_AVAILABLE = ~0ULL;

// Clock event reason bits (nvmlClocksEventReasons*). Formerly named "clocks throttle reasons".
inline constexpr unsigned long long nvmlClocksEventReasonGpuIdle = 0x0000000000000001ULL;
inline constexpr unsigned long long nvmlClocksEventReasonApplicationsClocksSetting = 0x0000000000000002ULL;
inline constexpr unsigned long long nvmlClocksEventReasonSwPowerCap = 0x0000000000000004ULL;
inline constexpr unsigned long long nvmlClocksEventReasonHwSlowdown = 0x0000000000000008ULL;
inline constexpr unsigned long long nvmlClocksEventReasonSyncBoost = 0x0000000000000010ULL;
inline constexpr unsigned long long nvmlClocksEventReasonSwThermalSlowdown = 0x0000000000000020ULL;
inline constexpr unsigned long long nvmlClocksEventReasonHwThermalSlowdown = 0x0000000000000040ULL;
inline constexpr unsigned long long nvmlClocksEventReasonHwPowerBrakeSlowdown = 0x0000000000000080ULL;
inline constexpr unsigned long long nvmlClocksEventReasonDisplayClockSetting = 0x0000000000000100ULL;

// ---- Function pointer types (exported names in comments) ------------------------------------------------------------
using PFN_nvmlInit_v2 = nvmlReturn_t (*)();
using PFN_nvmlShutdown = nvmlReturn_t (*)();
using PFN_nvmlDeviceGetCount_v2 = nvmlReturn_t (*)(unsigned int* deviceCount);
using PFN_nvmlDeviceGetHandleByIndex_v2 = nvmlReturn_t (*)(unsigned int index, nvmlDevice_t* device);
using PFN_nvmlSystemGetDriverVersion = nvmlReturn_t (*)(char* version, unsigned int length);
using PFN_nvmlSystemGetNVMLVersion = nvmlReturn_t (*)(char* version, unsigned int length);
using PFN_nvmlDeviceGetName = nvmlReturn_t (*)(nvmlDevice_t device, char* name, unsigned int length);
using PFN_nvmlDeviceGetUUID = nvmlReturn_t (*)(nvmlDevice_t device, char* uuid, unsigned int length);
using PFN_nvmlDeviceGetPciInfo_v3 = nvmlReturn_t (*)(nvmlDevice_t device, nvmlPciInfo_t* pci);
using PFN_nvmlDeviceGetMemoryInfo = nvmlReturn_t (*)(nvmlDevice_t device, nvmlMemory_t* memory);
using PFN_nvmlDeviceGetMemoryInfo_v2 = nvmlReturn_t (*)(nvmlDevice_t device, nvmlMemory_v2_t* memory);
using PFN_nvmlDeviceGetUtilizationRates = nvmlReturn_t (*)(nvmlDevice_t device, nvmlUtilization_t* utilization);
using PFN_nvmlDeviceGetTemperatureV = nvmlReturn_t (*)(nvmlDevice_t device, nvmlTemperature_t* temperature);
using PFN_nvmlDeviceGetTemperature = nvmlReturn_t (*)(nvmlDevice_t device, nvmlTemperatureSensors_t sensor, unsigned int* temp);
using PFN_nvmlDeviceGetClockInfo = nvmlReturn_t (*)(nvmlDevice_t device, nvmlClockType_t type, unsigned int* clockMhz);
using PFN_nvmlDeviceGetMaxClockInfo = nvmlReturn_t (*)(nvmlDevice_t device, nvmlClockType_t type, unsigned int* clockMhz);
using PFN_nvmlDeviceGetPowerUsage = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* milliwatts);
using PFN_nvmlDeviceGetEnforcedPowerLimit = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* limitMilliwatts);
using PFN_nvmlDeviceGetNumFans = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* numFans);
using PFN_nvmlDeviceGetPowerManagementDefaultLimit = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* limitMilliwatts);
using PFN_nvmlDeviceGetBAR1MemoryInfo = nvmlReturn_t (*)(nvmlDevice_t device, nvmlBAR1Memory_t* memory);
using PFN_nvmlDeviceGetCurrentClocksEventReasons = nvmlReturn_t (*)(nvmlDevice_t device, unsigned long long* reasons);
using PFN_nvmlDeviceGetCurrentClocksThrottleReasons = nvmlReturn_t (*)(nvmlDevice_t device, unsigned long long* reasons);
using PFN_nvmlDeviceGetCurrPcieLinkGeneration = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* gen);
using PFN_nvmlDeviceGetCurrPcieLinkWidth = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* width);
using PFN_nvmlDeviceGetMaxPcieLinkGeneration = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* gen);
using PFN_nvmlDeviceGetMaxPcieLinkWidth = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* width);
using PFN_nvmlDeviceGetPcieThroughput = nvmlReturn_t (*)(nvmlDevice_t device, nvmlPcieUtilCounter_t counter, unsigned int* kbPerSecond);
using PFN_nvmlDeviceGetGraphicsRunningProcesses_v3 = nvmlReturn_t (*)(nvmlDevice_t device, unsigned int* infoCount, nvmlProcessInfo_t* infos);

}  // namespace ludoris::inventory::nvml
