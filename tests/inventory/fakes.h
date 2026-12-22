#pragma once
// Fixture providers for unit tests. These live only under tests\ and are injected through the provider interfaces.
#include "inventory/hardware_service.h"
#include "inventory/providers.h"
#include "smbios_fixtures.h"

#include <functional>

namespace ludoris::inventory::testing {

struct FakeDxgi final : IDxgiAdapterProvider {
    Result<std::vector<DxgiAdapterInfo>> result = std::vector<DxgiAdapterInfo>{};
    Result<std::vector<DxgiAdapterInfo>> enumerate() override { return result; }
};

struct FakeNvml final : INvmlProvider {
    NvmlRuntimeInfo info;
    std::vector<NvmlDeviceInfo> deviceList;
    NvmlSample sampleValue;
    Measured<bool> processMemory = Measured<bool>::missing(MetricStatus::Unsupported, "fixture");
    int sampleCalls = 0;
    NvmlRuntimeInfo runtime() override { return info; }
    std::vector<NvmlDeviceInfo> devices() override { return deviceList; }
    Result<NvmlSample> sample(unsigned index, const NvmlSampleOptions&) override {
        ++sampleCalls;
        for (const auto& d : deviceList)
            if (d.index == index) return sampleValue;
        return makeError(ErrorCode::NotFound, Subsystem::Inventory, "no such device");
    }
    Measured<bool> probeProcessMemory(unsigned) override { return processMemory; }
};

struct FakeCpu final : ICpuProbe {
    Result<CpuInfo> result = CpuInfo{};
    Result<CpuInfo> query() override { return result; }
};
struct FakeMemoryCounters final : IMemoryCounters {
    Result<MemoryCounters> result = MemoryCounters{};
    Result<MemoryCounters> query() override { return result; }
};
struct FakeSmbios final : ISmbiosSource {
    Result<std::vector<std::uint8_t>> result = std::vector<std::uint8_t>{};
    Result<std::vector<std::uint8_t>> readRawTable() override { return result; }
};
struct FakeStorage final : IStorageProbe {
    Result<StorageInfo> pathResult = StorageInfo{};
    std::vector<StorageInfo> fixed;
    std::wstring lastPath;
    Result<StorageInfo> describePath(const std::wstring& p) override {
        lastPath = p;
        return pathResult;
    }
    std::vector<StorageInfo> describeFixedVolumes() override { return fixed; }
};
struct FakeDisplay final : IDisplayProbe {
    Result<std::vector<DisplayInfo>> result = std::vector<DisplayInfo>{};
    Result<std::vector<DisplayInfo>> query() override { return result; }
};
struct FakeOs final : IOsProbe {
    Result<OsInfo> result = OsInfo{};
    Result<OsInfo> query() override { return result; }
};
struct FakeEnvironment final : ICapabilityEnvironment {
    Result<TokenFacts> token = TokenFacts{};
    ProbeOutcome pdh{MetricStatus::Ok, "fixture counter"};
    ProbeOutcome presentMon{MetricStatus::Ok, "fixture binary"};
    ProbeOutcome ghidra{MetricStatus::Unsupported, "not configured"};
    std::vector<std::string> pdhQueries;
    Result<TokenFacts> tokenFacts() override { return token; }
    ProbeOutcome probePdhCounter(std::string_view o, std::string_view c) override {
        pdhQueries.push_back(std::string(o) + "/" + std::string(c));
        return pdh;
    }
    ProbeOutcome probePresentMonBinary() override { return presentMon; }
    ProbeOutcome probeGhidra() override { return ghidra; }
};

inline DxgiAdapterInfo nvidiaAdapter(unsigned bus, std::string name = "NVIDIA GeForce RTX 5090", unsigned deviceId = 0x2B85) {
    DxgiAdapterInfo a;
    a.luid = "0x00000000000100" + std::to_string(bus);
    a.name = std::move(name);
    a.vendorId = kVendorNvidia;
    a.deviceId = deviceId;
    a.subsystemId = 0x89E41043;
    a.revision = 0xA1;
    a.dedicatedVramBytes = Measured<std::int64_t>::ok(34'190'958'592LL);
    a.umdDriverVersion = Measured<std::string>::ok("32.0.16.2147");
    a.pci = PciAddress{0, bus, 0, 0};
    a.pciLocation = Measured<std::string>::ok(pciLocationString(*a.pci));
    return a;
}

inline DxgiAdapterInfo amdAdapter(unsigned bus = 0x79) {
    DxgiAdapterInfo a;
    a.luid = "0x0000000000018900";
    a.name = "AMD Radeon(TM) Graphics";
    a.vendorId = 0x1002;
    a.deviceId = 0x13C0;
    a.dedicatedVramBytes = Measured<std::int64_t>::ok(2'119'974'912LL);
    a.umdDriverVersion = Measured<std::string>::ok("32.0.21030.2001");
    a.pci = PciAddress{0, bus, 0, 0};
    a.pciLocation = Measured<std::string>::ok(pciLocationString(*a.pci));
    return a;
}

inline DxgiAdapterInfo warpAdapter() {
    DxgiAdapterInfo a;
    a.luid = "0x0000000000000001";
    a.name = "Microsoft Basic Render Driver";
    a.vendorId = kVendorMicrosoft;
    a.deviceId = 0x8C;
    a.softwareFlag = true;
    a.basicRenderDriver = true;
    a.dedicatedVramBytes = Measured<std::int64_t>::missing(MetricStatus::NotCollected, "none");
    a.pciLocation = Measured<std::string>::missing(MetricStatus::Unsupported, "software adapter");
    return a;
}

inline NvmlDeviceInfo nvmlDevice(unsigned index, unsigned bus, unsigned deviceId = 0x2B85) {
    NvmlDeviceInfo d;
    d.index = index;
    d.name = Measured<std::string>::ok("NVIDIA GeForce RTX 5090");
    d.uuid = Measured<std::string>::ok("GPU-00000000-0000-0000-0000-00000000000" + std::to_string(index));
    d.pci = PciAddress{0, bus, 0, 0};
    d.pciBusId = Measured<std::string>::ok(pciBusIdString(*d.pci));
    d.pciVendorId = kVendorNvidia;
    d.pciDeviceId = deviceId;
    d.pciSubsystemId = 0x89E41043;
    d.pciIdsKnown = true;
    d.totalMemoryBytes = Measured<std::int64_t>::ok(34'190'958'592LL);
    d.pcieGenerationMax = Measured<int>::ok(5);
    d.pcieWidthMax = Measured<int>::ok(16);
    d.pcieGenerationCurrent = Measured<int>::ok(2);
    d.pcieWidthCurrent = Measured<int>::ok(8);
    return d;
}

inline NvmlSample allOkSample() {
    NvmlSample s;
    for (auto& v : s.values) v = Measured<double>::ok(1.0, SourceRef{"nvml", "", "device"});
    return s;
}

inline NvmlRuntimeInfo nvmlOk(unsigned devices) {
    NvmlRuntimeInfo r;
    r.status = MetricStatus::Ok;
    r.libraryPath = "fixture";
    r.signer = "NVIDIA Corporation";
    r.nvmlVersion = "13.0";
    r.driverVersion = "999.99";
    r.deviceCount = devices;
    return r;
}

inline NvmlRuntimeInfo nvmlMissing() {
    NvmlRuntimeInfo r;
    r.status = MetricStatus::Unsupported;
    r.reason = "nvml.dll not found";
    return r;
}

// A coherent fixture: one RTX 5090 (bus 1) plus an AMD iGPU and a software adapter.
struct Fixture {
    std::shared_ptr<FakeDxgi> dxgi = std::make_shared<FakeDxgi>();
    std::shared_ptr<FakeNvml> nvml = std::make_shared<FakeNvml>();
    std::shared_ptr<FakeCpu> cpu = std::make_shared<FakeCpu>();
    std::shared_ptr<FakeMemoryCounters> memory = std::make_shared<FakeMemoryCounters>();
    std::shared_ptr<FakeSmbios> smbios = std::make_shared<FakeSmbios>();
    std::shared_ptr<FakeStorage> storage = std::make_shared<FakeStorage>();
    std::shared_ptr<FakeDisplay> display = std::make_shared<FakeDisplay>();
    std::shared_ptr<FakeOs> os = std::make_shared<FakeOs>();
    std::shared_ptr<FakeEnvironment> env = std::make_shared<FakeEnvironment>();

    Fixture() {
        dxgi->result = std::vector<DxgiAdapterInfo>{warpAdapter(), nvidiaAdapter(1), amdAdapter()};
        nvml->info = nvmlOk(1);
        nvml->deviceList = {nvmlDevice(0, 1)};
        nvml->sampleValue = allOkSample();
        nvml->processMemory = Measured<bool>::ok(true);

        CpuInfo c;
        c.brand = "Fixture CPU";
        c.vendor = "AuthenticAMD";
        c.logicalProcessors = 32;
        c.physicalCores = 16;
        c.packages = 1;
        c.processorGroups = 1;
        c.microarchitecture = Measured<std::string>::missing(MetricStatus::Unsupported, "not listed");
        c.l1dBytes = Measured<std::int64_t>::ok(49152);
        c.l2Bytes = Measured<std::int64_t>::ok(1048576);
        c.l3Bytes = Measured<std::int64_t>::ok(33554432);
        c.nominalMhz = Measured<double>::ok(4300.0);
        cpu->result = c;

        MemoryCounters mc;
        mc.totalPhysical = ByteCount{134'813'700'096LL};
        mc.availablePhysical = ByteCount{80'000'000'000LL};
        mc.commitTotal = ByteCount{60'000'000'000LL};
        mc.commitLimit = ByteCount{140'000'000'000LL};
        mc.installedPhysicalBytes = Measured<std::int64_t>::ok(137'438'953'472LL);
        memory->result = mc;

        Type17Spec a, b;
        b.handle = 0x1101;
        b.locator = "DIMM_B1";
        smbios->result = rawWrap(concat({type16(), type17(a), type17(b), endOfTable()}));

        StorageInfo st;
        st.volume = "C:";
        st.deviceModel = Measured<std::string>::ok("Fixture NVMe");
        st.busType = Measured<std::string>::ok("NVMe");
        st.mediaType = Measured<std::string>::ok("SSD");
        st.deviceCapacityBytes = Measured<std::int64_t>::ok(4'000'787'030'016LL);
        st.volumeTotalBytes = ByteCount{3'999'535'198'208LL};
        st.volumeFreeBytes = ByteCount{988'611'747'840LL};
        st.volumeSpaceStatus = MetricStatus::Ok;
        st.linkNegotiated = Measured<std::string>::ok("PCIe 4.0 x4");
        st.linkMaximum = Measured<std::string>::ok("PCIe 4.0 x4");
        st.mappingStatus = MetricStatus::Ok;
        st.physicalDriveNumber = Measured<int>::ok(1);
        storage->pathResult = st;
        storage->fixed = {st};

        DisplayInfo d;
        d.deviceName = "\\\\.\\DISPLAY1";
        d.width = 3840;
        d.height = 2160;
        d.refreshHz = Measured<double>::ok(240.016);
        d.hdrEnabled = Measured<bool>::ok(false);
        d.adapterLuid = "0x00000000000100" + std::to_string(1);
        display->result = std::vector<DisplayInfo>{d};

        OsInfo o;
        o.build = "10.0.26300.1";
        o.displayVersion = Measured<std::string>::ok("26H2");
        o.hagsState = Measured<std::string>::ok("enabled (HwSchMode=2)");
        os->result = o;

        TokenFacts t;
        env->token = t;  // not elevated, no groups
    }

    HardwareProviders providers() const {
        HardwareProviders p;
        p.cpu = cpu;
        p.memoryCounters = memory;
        p.smbios = smbios;
        p.storage = storage;
        p.display = display;
        p.os = os;
        p.dxgi = dxgi;
        p.nvml = nvml;
        p.environment = env;
        return p;
    }
};

}  // namespace ludoris::inventory::testing
