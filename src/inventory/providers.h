#pragma once
// Provider interfaces for the hardware inventory. Every OS, driver or firmware access goes through one of these,
// so unit tests can inject fixtures that live only under tests\. The production implementations are in the
// *_probe.cpp / dxgi_provider.cpp / nvml/ files of this directory.
#include "../domain/dto/hardware.h"
#include "../domain/measured.h"
#include "../domain/result.h"
#include "../platform/process_token.h"

#include <array>
#include <compare>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::inventory {

inline constexpr unsigned kVendorNvidia = 0x10DE;
inline constexpr unsigned kVendorMicrosoft = 0x1414;  // "Microsoft Basic Render Driver" / WARP

// ---- PCI identity -------------------------------------------------------------------------------------------------
struct PciAddress {
    unsigned domain = 0;
    unsigned bus = 0;
    unsigned device = 0;
    unsigned function = 0;
    auto operator<=>(const PciAddress&) const = default;
};
std::string pciAdapterKey(const PciAddress& a);       // "pci:0000:01:00.0": stable across reboots
std::string pciLocationString(const PciAddress& a);   // "01:00.0" (bus:device.function)
std::string pciBusIdString(const PciAddress& a);      // "00000000:01:00.0" (NVML / nvidia-smi style)
// Accepts "00000000:01:00.0" and the short "01:00.0" form (domain 0). Case-insensitive hex.
std::optional<PciAddress> parsePciBusId(std::string_view text);

// ---- CPU / memory / storage / display / OS ------------------------------------------------------------------------
class ICpuProbe {
public:
    virtual ~ICpuProbe() = default;
    virtual Result<CpuInfo> query() = 0;
};

struct MemoryCounters {
    ByteCount totalPhysical;
    ByteCount availablePhysical;
    ByteCount commitTotal;
    ByteCount commitLimit;
    Measured<std::int64_t> installedPhysicalBytes;
};
class IMemoryCounters {
public:
    virtual ~IMemoryCounters() = default;
    virtual Result<MemoryCounters> query() = 0;
};

// Raw bytes exactly as GetSystemFirmwareTable('RSMB', 0, ...) returns them (RawSMBIOSData header + table).
class ISmbiosSource {
public:
    virtual ~ISmbiosSource() = default;
    virtual Result<std::vector<std::uint8_t>> readRawTable() = 0;
};

class IStorageProbe {
public:
    virtual ~IStorageProbe() = default;
    // Maps a file or directory path (UTF-16, long paths allowed) to its volume and backing physical device.
    virtual Result<StorageInfo> describePath(const std::wstring& path) = 0;
    // One entry per local fixed volume that has a drive letter.
    virtual std::vector<StorageInfo> describeFixedVolumes() = 0;
};

class IPowerProbe {
public:
    virtual ~IPowerProbe() = default;
    virtual Measured<bool> batteryPresent() = 0;
};

class IDisplayProbe {
public:
    virtual ~IDisplayProbe() = default;
    virtual Result<std::vector<DisplayInfo>> query() = 0;
};

struct OsInfo {
    std::string build;                        // "10.0.26300.1234"
    Measured<std::string> displayVersion;     // e.g. "25H2" when the registry has it
    Measured<std::string> hagsState;          // hardware-accelerated GPU scheduling: "enabled" / "disabled"
};
class IOsProbe {
public:
    virtual ~IOsProbe() = default;
    virtual Result<OsInfo> query() = 0;
};

// ---- GPUs: DXGI / D3DKMT ------------------------------------------------------------------------------------------
struct DxgiAdapterInfo {
    std::string luid;                         // session-local, "0x" + 16 hex digits
    std::string name;
    unsigned vendorId = 0;
    unsigned deviceId = 0;
    unsigned subsystemId = 0;
    unsigned revision = 0;
    bool softwareFlag = false;                // DXGI_ADAPTER_FLAG_SOFTWARE
    bool basicRenderDriver = false;           // Microsoft Basic Render Driver identity (vendor 0x1414 device 0x8C)
    Measured<std::int64_t> dedicatedVramBytes;
    Measured<std::string> umdDriverVersion;   // user-mode driver version from CheckInterfaceSupport
    std::optional<PciAddress> pci;            // from D3DKMTQueryAdapterInfo(KMTQAITYPE_ADAPTERADDRESS)
    Measured<std::string> pciLocation;        // status for the lookup above
    Measured<std::string> hags;               // hardware-accelerated GPU scheduling for this adapter (WDDM 2.7 caps)
    Measured<bool> integrated;                // DXCore IsIntegrated
    bool isSoftware() const { return softwareFlag || basicRenderDriver; }
};
class IDxgiAdapterProvider {
public:
    virtual ~IDxgiAdapterProvider() = default;
    virtual Result<std::vector<DxgiAdapterInfo>> enumerate() = 0;
};

// ---- GPUs: NVML ---------------------------------------------------------------------------------------------------
struct NvmlRuntimeInfo {
    MetricStatus status = MetricStatus::NotCollected;  // Ok only when NVML is loaded, signed by NVIDIA and initialised
    std::string reason;
    std::string libraryPath;
    std::string signer;
    std::string nvmlVersion;
    std::string driverVersion;
    unsigned deviceCount = 0;
};

struct NvmlDeviceInfo {
    unsigned index = 0;                       // session-local
    Measured<std::string> name;
    Measured<std::string> uuid;               // internal only; never exported
    Measured<std::string> pciBusId;
    std::optional<PciAddress> pci;
    unsigned pciVendorId = 0;
    unsigned pciDeviceId = 0;
    unsigned pciSubsystemId = 0;
    bool pciIdsKnown = false;
    Measured<std::int64_t> totalMemoryBytes;
    Measured<int> maxClockGraphicsMhz;
    Measured<int> maxClockMemoryMhz;
    Measured<int> maxClockSmMhz;
    Measured<std::int64_t> powerLimitMilliwatts;
    Measured<int> pcieGenerationMax;
    Measured<int> pcieWidthMax;
    Measured<int> pcieGenerationCurrent;
    Measured<int> pcieWidthCurrent;
    Measured<int> fanCount;
    Measured<std::int64_t> defaultPowerLimitMilliwatts;
    Measured<std::int64_t> bar1TotalBytes;    // the window the processor has into video memory (Resizable BAR)
};

// Every gpu.* channel of metric_registry.cpp, in a fixed order.
enum class GpuMetric : std::size_t {
    UtilPercent,
    MemUtilPercent,
    MemUsedBytes,
    MemTotalBytes,
    TemperatureC,
    ClockGraphicsMhz,
    ClockMemoryMhz,
    ClockSmMhz,
    PowerMw,
    ClockEventReasons,
    PcieGenerationCurrent,
    PcieWidthCurrent,
    PcieTxKbPerS,
    PcieRxKbPerS,
    Count
};
inline constexpr std::size_t kGpuMetricCount = static_cast<std::size_t>(GpuMetric::Count);
std::string_view gpuMetricId(GpuMetric m);  // the registry id, e.g. "gpu.util_percent"

struct NvmlSample {
    std::array<Measured<double>, kGpuMetricCount> values;
    const Measured<double>& at(GpuMetric m) const { return values[static_cast<std::size_t>(m)]; }
    Measured<double>& at(GpuMetric m) { return values[static_cast<std::size_t>(m)]; }
};

struct NvmlSampleOptions {
    // nvmlDeviceGetPcieThroughput blocks for roughly 20 ms per counter (it integrates over a short window), so a
    // 1 Hz sampler that does not need PCIe throughput can switch it off. Skipped channels are NotCollected.
    bool pcieThroughput = true;
};

class INvmlProvider {
public:
    virtual ~INvmlProvider() = default;
    virtual NvmlRuntimeInfo runtime() = 0;
    virtual std::vector<NvmlDeviceInfo> devices() = 0;
    // Board-level sample (about a dozen NVML calls, no heap use on the success path; ~60 ms mostly from the two
    // blocking PCIe throughput counters, see NvmlSampleOptions). Error when the
    // runtime is not loaded or the device index is unknown.
    virtual Result<NvmlSample> sample(unsigned deviceIndex, const NvmlSampleOptions& options = {}) = 0;
    // Calls the process-list API once on the device: Ok only if per-process GPU memory numbers are returned.
    virtual Measured<bool> probeProcessMemory(unsigned deviceIndex) = 0;
};

// ---- Capability environment ---------------------------------------------------------------------------------------
struct ProbeOutcome {
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason;
};

class ICapabilityEnvironment {
public:
    virtual ~ICapabilityEnvironment() = default;
    virtual Result<TokenFacts> tokenFacts() = 0;
    // Proves the PDH counter exists and is readable by this token: English object/counter names, wildcard instances.
    virtual ProbeOutcome probePdhCounter(std::string_view englishObject, std::string_view englishCounter) = 0;
    // Binary present at the configured path, SHA-256 equals the lock file, Authenticode signer is Intel. Never runs it.
    virtual ProbeOutcome probePresentMonBinary() = 0;
    // GHIDRA_INSTALL_DIR or the configured path contains support\analyzeHeadless.bat. Never executes it.
    virtual ProbeOutcome probeGhidra() = 0;
};

}  // namespace ludoris::inventory

namespace ludoris::inventory {

// The full set of providers a HardwareService needs. Production code fills it with makeSystemProviders();
// unit tests fill it with fixtures from tests\.
struct HardwareProviders {
    std::shared_ptr<ICpuProbe> cpu;
    std::shared_ptr<IMemoryCounters> memoryCounters;
    std::shared_ptr<ISmbiosSource> smbios;
    std::shared_ptr<IStorageProbe> storage;
    std::shared_ptr<IDisplayProbe> display;
    std::shared_ptr<IOsProbe> os;
    std::shared_ptr<IDxgiAdapterProvider> dxgi;
    std::shared_ptr<INvmlProvider> nvml;
    std::shared_ptr<ICapabilityEnvironment> environment;
    std::shared_ptr<IPowerProbe> power;          // optional: without it the battery state is unknown
};

}  // namespace ludoris::inventory
