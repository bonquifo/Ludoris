#pragma once
#include "../measured.h"
#include "../units.h"
#include "../uuid.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris {

struct CpuInfo {
    std::string brand;
    std::string vendor;
    int family = 0;
    int model = 0;
    int stepping = 0;
    Measured<std::string> microarchitecture;      // from a versioned lookup table; Unknown when not listed
    int packages = 0;
    int physicalCores = 0;
    int logicalProcessors = 0;
    int processorGroups = 0;
    Measured<std::int64_t> l1dBytes;
    Measured<std::int64_t> l2Bytes;
    Measured<std::int64_t> l3Bytes;
    Measured<double> nominalMhz;                  // reported nominal, not a measured clock
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CpuInfo, brand, vendor, family, model, stepping, microarchitecture,
                                                packages, physicalCores, logicalProcessors, processorGroups, l1dBytes,
                                                l2Bytes, l3Bytes, nominalMhz)

struct MemoryModule {
    std::string locator;
    Measured<std::int64_t> sizeBytes;
    Measured<int> speedMtPerS;
    Measured<int> configuredSpeedMtPerS;
    Measured<std::string> type;                   // DDR4 / DDR5 ...
    Measured<std::string> manufacturer;
    Measured<std::string> partNumber;             // never the serial number
    std::string bankLocator;                      // SMBIOS; with the locator it can name the channel
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MemoryModule, locator, sizeBytes, speedMtPerS, configuredSpeedMtPerS,
                                                type, manufacturer, partNumber, bankLocator)

struct MemoryInfo {
    ByteCount totalPhysical;
    ByteCount availablePhysical;
    ByteCount commitTotal;
    ByteCount commitLimit;
    std::vector<MemoryModule> modules;
    Measured<std::string> channelMode;            // Unknown unless verifiable; never inferred from module count
    // Additive (inventory H1). totalPhysical/available/commit* are valid only when countersStatus is Ok.
    Measured<std::int64_t> installedPhysicalBytes;  // GetPhysicallyInstalledSystemMemory (firmware-reported; can exceed the usable total)
    MetricStatus countersStatus = MetricStatus::NotCollected;
    std::string countersReason;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MemoryInfo, totalPhysical, availablePhysical, commitTotal, commitLimit,
                                                modules, channelMode, installedPhysicalBytes, countersStatus,
                                                countersReason)

struct StorageInfo {
    std::string volume;                           // e.g. "D:"
    Measured<std::string> deviceModel;
    Measured<std::string> busType;                // NVMe | SATA | USB | ...
    Measured<std::string> mediaType;              // SSD | HDD | Unspecified
    Measured<std::int64_t> deviceCapacityBytes;
    ByteCount volumeTotalBytes;
    ByteCount volumeFreeBytes;
    Measured<std::string> linkNegotiated;         // e.g. "PCIe 4.0 x4"
    Measured<std::string> linkMaximum;
    MetricStatus mappingStatus = MetricStatus::NotCollected;  // Ambiguous for spanned/RAID/Storage Spaces
    std::string mappingNote;
    // Additive (inventory H1). volumeTotalBytes/volumeFreeBytes are valid only when volumeSpaceStatus is Ok.
    MetricStatus volumeSpaceStatus = MetricStatus::NotCollected;
    std::string volumeSpaceReason;
    Measured<int> physicalDriveNumber;            // N of PhysicalDriveN; absent when the mapping is ambiguous
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StorageInfo, volume, deviceModel, busType, mediaType,
                                                deviceCapacityBytes, volumeTotalBytes, volumeFreeBytes, linkNegotiated,
                                                linkMaximum, mappingStatus, mappingNote, volumeSpaceStatus,
                                                volumeSpaceReason, physicalDriveNumber)

struct DisplayInfo {
    std::string deviceName;
    int width = 0;
    int height = 0;
    Measured<double> refreshHz;
    Measured<bool> hdrEnabled;
    std::string adapterLuid;                      // owning adapter at snapshot time (hex)
    Measured<std::string> connection;             // DisplayPort | HDMI | DVI | VGA | internal | ...
    Measured<std::string> monitorName;            // the monitor's own name, sanitized and cut at 64 characters
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DisplayInfo, deviceName, width, height, refreshHz, hdrEnabled, adapterLuid,
                                                connection, monitorName)

enum class AdapterMappingQuality { ExactPci, VendorDeviceUnique, Ambiguous, NvmlUnavailable, NotNvidia };
LUDORIS_ENUM(AdapterMappingQuality, {AdapterMappingQuality::ExactPci, "exact_pci"},
             {AdapterMappingQuality::VendorDeviceUnique, "vendor_device_unique"},
             {AdapterMappingQuality::Ambiguous, "ambiguous"},
             {AdapterMappingQuality::NvmlUnavailable, "nvml_unavailable"},
             {AdapterMappingQuality::NotNvidia, "not_nvidia"})

struct GpuInfo {
    std::string adapterKey;                       // stable key: PCI address, e.g. "pci:0000:01:00.0"
    std::string luid;                             // session-local; re-resolve by PCI address after reboot
    std::string name;
    unsigned vendorId = 0;
    unsigned deviceId = 0;
    unsigned subsystemId = 0;
    unsigned revision = 0;
    bool isNvidia = false;
    bool isSoftware = false;
    Measured<std::int64_t> dedicatedVramBytes;
    Measured<std::string> pciLocation;            // bus:device.function
    Measured<std::string> driverVersion;
    Measured<std::string> pcieCurrent;            // "Gen5 x16" - current, power-state dependent
    Measured<std::string> pcieMaximum;
    std::optional<std::string> nvmlUuid;          // internal only; redacted from exports
    AdapterMappingQuality mappingQuality = AdapterMappingQuality::NotNvidia;
    bool selectedForCapture = false;
    // Additive (inventory H1).
    std::optional<unsigned> nvmlIndex;            // session-local NVML device index when mapped
    std::string mappingNote;                      // why the mapping quality is what it is
    Measured<bool> integrated;                    // built into the processor (DXCore)
    Measured<double> powerLimitWatts;             // the limit in force (NVML)
    Measured<int> fanCount;                       // NVML
    Measured<double> defaultPowerLimitWatts;      // NVML; the card's own limit before any change
    Measured<std::int64_t> bar1Bytes;             // NVML BAR1 size; large when Resizable BAR is on
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(GpuInfo, adapterKey, luid, name, vendorId, deviceId, subsystemId,
                                                revision, isNvidia, isSoftware, dedicatedVramBytes, pciLocation,
                                                driverVersion, pcieCurrent, pcieMaximum, nvmlUuid, mappingQuality,
                                                selectedForCapture, nvmlIndex, mappingNote, integrated, powerLimitWatts,
                                                fanCount, defaultPowerLimitWatts, bar1Bytes)

// The mainboard and its memory slots, empty ones included. Never a serial number or asset tag.
struct MemorySlot {
    std::string locator;
    bool populated = false;
    Measured<std::int64_t> sizeBytes;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(MemorySlot, locator, populated, sizeBytes)

struct PlatformInfo {
    Measured<std::string> boardManufacturer;
    Measured<std::string> boardProduct;
    std::vector<MemorySlot> memorySlots;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PlatformInfo, boardManufacturer, boardProduct, memorySlots)

// Immutable once stored: editing a game profile must never alter a snapshot.
struct HardwareSnapshot {
    SnapshotId id;
    UtcMicros collectedUtc;
    std::string osBuild;                          // e.g. "10.0.26300.1234"
    CpuInfo cpu;
    MemoryInfo memory;
    std::vector<StorageInfo> storage;
    std::vector<DisplayInfo> displays;
    std::vector<GpuInfo> gpus;
    std::map<std::string, std::string> driverVersions;
    std::map<std::string, MetricStatus> capabilityStatuses;
    std::string freshnessNote;                    // sources and freshness of the collected fields
    Measured<std::string> formFactor;             // desktop | laptop (SMBIOS chassis type and battery)
    PlatformInfo platform;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HardwareSnapshot, id, collectedUtc, osBuild, cpu, memory, storage,
                                                displays, gpus, driverVersions, capabilityStatuses, freshnessNote,
                                                formFactor, platform)

}  // namespace ludoris
