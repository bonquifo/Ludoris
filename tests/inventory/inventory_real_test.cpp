// Runs against this host with the real providers. No elevation is needed or used; unsupported/denied is asserted as a
// status where this host is known to lack the right (for example real-time tracing rights).
#include "inventory/file_trust.h"
#include "inventory/hardware_service.h"
#include "inventory/nvml/nvml_library.h"
#include "inventory/snapshot_json.h"
#include "inventory/memory_probe.h"
#include "inventory/storage_probe.h"
#include "inventory/text_util.h"
#include "platform/process_token.h"
#include "platform/win_handle.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

using namespace ludoris;
using namespace ludoris::inventory;

namespace {

HardwareService& service() {
    static HardwareService svc = HardwareService::createDefault();
    return svc;
}

const HardwareSnapshot& snapshot() {
    static const HardwareSnapshot snap = [] {
        auto r = service().snapshot();
        EXPECT_TRUE(r) << (r ? "" : r.error().userMessage);
        return r ? r.value() : HardwareSnapshot{};
    }();
    return snap;
}

const GpuInfo* findNvidia() {
    for (const auto& g : snapshot().gpus)
        if (g.isNvidia) return &g;
    return nullptr;
}

// Runs a console tool without a window and returns its stdout. nullopt when the tool cannot be started.
std::optional<std::string> runTool(const std::wstring& commandLine) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE readRaw = nullptr, writeRaw = nullptr;
    if (!CreatePipe(&readRaw, &writeRaw, &sa, 0)) return std::nullopt;
    UniqueHandle read(readRaw), write(writeRaw);
    SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write.get();
    si.hStdError = write.get();
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = commandLine;
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return std::nullopt;
    UniqueHandle process(pi.hProcess), thread(pi.hThread);
    write.reset();
    std::string out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(read.get(), buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    WaitForSingleObject(process.get(), 30000);
    return out;
}

std::string lowerCopy(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out;
    std::stringstream ss(line);
    std::string cell;
    while (std::getline(ss, cell, ',')) {
        const auto b = cell.find_first_not_of(" \t\r\n");
        const auto e = cell.find_last_not_of(" \t\r\n");
        out.push_back(b == std::string::npos ? "" : cell.substr(b, e - b + 1));
    }
    return out;
}

void walkNoValueWithoutOk(const nlohmann::json& j, const std::string& path, int& measured) {
    if (j.is_object()) {
        if (j.contains("status") && j.contains("value") && j["status"].is_string()) {
            ++measured;
            if (j["status"] != "ok") EXPECT_TRUE(j["value"].is_null()) << path;
            else EXPECT_FALSE(j["value"].is_null()) << path;
        }
        for (auto it = j.begin(); it != j.end(); ++it) walkNoValueWithoutOk(it.value(), path + "/" + it.key(), measured);
    } else if (j.is_array()) {
        for (size_t i = 0; i < j.size(); ++i) walkNoValueWithoutOk(j[i], path + "[" + std::to_string(i) + "]", measured);
    }
}

}  // namespace

TEST(InventoryReal, NvidiaAdapterIsFoundAndMapsByExactPci) {
    const GpuInfo* g = findNvidia();
    ASSERT_NE(g, nullptr) << "this host has an RTX 5090";
    EXPECT_NE(g->name.find("RTX 5090"), std::string::npos) << g->name;
    EXPECT_EQ(g->mappingQuality, AdapterMappingQuality::ExactPci) << g->mappingNote;
    EXPECT_TRUE(g->nvmlIndex.has_value());
    EXPECT_FALSE(g->isSoftware);
    EXPECT_EQ(g->adapterKey.rfind("pci:", 0), 0u);
    EXPECT_TRUE(g->pciLocation.hasValue());
}

TEST(InventoryReal, AmdIntegratedGpuIsListedAsNonNvidia) {
    bool found = false;
    for (const auto& g : snapshot().gpus) {
        if (g.vendorId != 0x1002) continue;
        found = true;
        EXPECT_FALSE(g.isNvidia);
        EXPECT_EQ(g.mappingQuality, AdapterMappingQuality::NotNvidia);
        EXPECT_FALSE(g.nvmlIndex.has_value());
        EXPECT_FALSE(g.pcieCurrent.hasValue());
        EXPECT_EQ(g.pcieCurrent.status, MetricStatus::Unsupported);
    }
    EXPECT_TRUE(found) << "the AMD Radeon integrated GPU must be listed";
}

TEST(InventoryReal, NoSoftwareAdapterIsListed) {
    for (const auto& g : snapshot().gpus) {
        EXPECT_FALSE(g.isSoftware);
        EXPECT_NE(g.name, "Microsoft Basic Render Driver");
        EXPECT_NE(g.vendorId, 0x1414u);
    }
}

TEST(InventoryReal, AdapterKeyReResolvesAndLuidIsNotTheKey) {
    const GpuInfo* g = findNvidia();
    ASSERT_NE(g, nullptr);
    auto again = service().resolveAdapterByKey(g->adapterKey);
    ASSERT_TRUE(again);
    EXPECT_EQ(again.value().name, g->name);
    EXPECT_EQ(g->adapterKey.find("0x"), std::string::npos) << "the key must not embed the session-local LUID";
}

TEST(InventoryReal, LogicalProcessorCountMatchesTheOsAcrossAllGroups) {
    const DWORD expected = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    ASSERT_GT(expected, 0u);
    EXPECT_EQ(static_cast<DWORD>(snapshot().cpu.logicalProcessors), expected);
    EXPECT_GE(snapshot().cpu.processorGroups, 1);
    EXPECT_GE(snapshot().cpu.physicalCores, 1);
    EXPECT_LE(snapshot().cpu.physicalCores, snapshot().cpu.logicalProcessors);
    EXPECT_FALSE(snapshot().cpu.brand.empty());
    EXPECT_FALSE(snapshot().cpu.vendor.empty());
    EXPECT_TRUE(snapshot().cpu.l3Bytes.hasValue() || snapshot().cpu.l3Bytes.status != MetricStatus::Ok);
    EXPECT_TRUE(snapshot().cpu.nominalMhz.hasValue());
    EXPECT_NE(snapshot().cpu.nominalMhz.reason.find("nominal"), std::string::npos);
}

TEST(InventoryReal, TotalMemoryMatchesGlobalMemoryStatusEx) {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    ASSERT_TRUE(GlobalMemoryStatusEx(&m));
    const auto& mem = snapshot().memory;
    EXPECT_EQ(mem.countersStatus, MetricStatus::Ok);
    // Physical memory total is constant; allow no drift beyond a page.
    EXPECT_NEAR(static_cast<double>(mem.totalPhysical.value), static_cast<double>(m.ullTotalPhys), 4096.0);
    EXPECT_GT(mem.availablePhysical.value, 0);
    EXPECT_LE(mem.availablePhysical.value, mem.totalPhysical.value);
    EXPECT_GT(mem.commitLimit.value, 0);
    ULONGLONG installedKb = 0;
    ASSERT_TRUE(GetPhysicallyInstalledSystemMemory(&installedKb));
    ASSERT_TRUE(mem.installedPhysicalBytes.hasValue());
    EXPECT_EQ(*mem.installedPhysicalBytes.value, static_cast<std::int64_t>(installedKb) * 1024);
}

TEST(InventoryReal, SmbiosModulesAreParsedAndChannelModeIsNotInferred) {
    const auto& mem = snapshot().memory;
    ASSERT_FALSE(mem.modules.empty()) << "this desktop publishes SMBIOS memory devices";
    for (const auto& m : mem.modules) {
        EXPECT_FALSE(m.locator.empty());
        ASSERT_TRUE(m.sizeBytes.hasValue());
        EXPECT_GT(*m.sizeBytes.value, 0);
        EXPECT_TRUE(m.type.hasValue()) << m.type.reason;
    }
    EXPECT_FALSE(mem.channelMode.hasValue());
    EXPECT_EQ(mem.channelMode.status, MetricStatus::NotCollected);
}

TEST(InventoryReal, SmbiosSerialNumbersNeverAppearInTheSnapshotJson) {
    // Read the raw firmware table independently, extract every string of every memory device's serial/asset fields
    // by parsing it with a separate minimal walker, and assert none of them leaks into the snapshot JSON.
    SystemSmbiosSource source;
    auto raw = source.readRawTable();
    ASSERT_TRUE(raw);
    const auto& bytes = raw.value();
    ASSERT_GT(bytes.size(), 8u);
    std::vector<std::string> secrets;
    std::vector<std::string> rawSecretFields;  // for the failure message
    size_t off = 8;
    while (off + 4 <= bytes.size()) {
        const std::uint8_t type = bytes[off];
        const std::uint8_t len = bytes[off + 1];
        if (len < 4 || off + len > bytes.size()) break;
        std::vector<std::string> strings;
        size_t p = off + len;
        while (p < bytes.size() && bytes[p] != 0) {
            size_t e = p;
            while (e < bytes.size() && bytes[e] != 0) ++e;
            strings.emplace_back(reinterpret_cast<const char*>(&bytes[p]), e - p);
            p = e + 1;
        }
        const size_t next = (strings.empty() ? off + len + 2 : p + 1);
        if (type == 17 && len >= 0x1B) {
            for (size_t field : {size_t{0x18}, size_t{0x19}}) {  // serial number, asset tag
                const std::uint8_t idx = bytes[off + field];
                if (idx >= 1 && idx <= strings.size()) rawSecretFields.push_back(strings[idx - 1]);
                if (idx >= 1 && idx <= strings.size() && strings[idx - 1].size() >= 4) secrets.push_back(strings[idx - 1]);
            }
        }
        if (type == 127) break;
        off = next;
    }
    // Firmware often fills the serial/asset fields with a generic placeholder (for example "Unknown") that is also
    // a legitimate manufacturer or part-number value. Such a string proves nothing about a leak, so compare only
    // strings that are not also reported through a permitted field.
    std::set<std::string> permitted;
    for (const auto& m : snapshot().memory.modules) {
        permitted.insert(m.locator);
        if (m.manufacturer.hasValue()) permitted.insert(*m.manufacturer.value);
        if (m.partNumber.hasValue()) permitted.insert(*m.partNumber.value);
    }
    std::vector<std::string> distinctive;
    for (const auto& s : secrets) if (!permitted.count(s)) distinctive.push_back(s);
    secrets = distinctive;
    const std::string json = snapshotToJson(snapshot()).dump();
    const std::string internal = nlohmann::json(snapshot()).dump();
    for (const auto& s : secrets) {
        EXPECT_EQ(json.find(s), std::string::npos) << "a serial number or asset tag leaked into the exported snapshot JSON";
        EXPECT_EQ(internal.find(s), std::string::npos) << "a serial number or asset tag leaked into the DTO JSON";
    }
    RecordProperty("serial_or_asset_strings_checked", std::to_string(secrets.size()));
    RecordProperty("serial_or_asset_fields_seen", std::to_string(rawSecretFields.size()));
}

TEST(InventoryReal, NvmlSampleReturnsOkValuesForTheCoreChannels) {
    const GpuInfo* g = findNvidia();
    ASSERT_NE(g, nullptr);
    ASSERT_TRUE(g->nvmlIndex.has_value());
    auto sample = service().nvml()->sample(*g->nvmlIndex);
    ASSERT_TRUE(sample) << sample.error().userMessage;
    for (GpuMetric m : {GpuMetric::UtilPercent, GpuMetric::MemUtilPercent, GpuMetric::MemUsedBytes, GpuMetric::MemTotalBytes, GpuMetric::TemperatureC,
                        GpuMetric::ClockGraphicsMhz, GpuMetric::ClockMemoryMhz, GpuMetric::ClockSmMhz, GpuMetric::PowerMw}) {
        const auto& v = sample.value().at(m);
        EXPECT_EQ(v.status, MetricStatus::Ok) << gpuMetricId(m) << ": " << v.reason;
        EXPECT_TRUE(v.value.has_value());
    }
    const auto& temp = sample.value().at(GpuMetric::TemperatureC);
    EXPECT_GT(*temp.value, 10.0);
    EXPECT_LT(*temp.value, 110.0);
    EXPECT_GT(*sample.value().at(GpuMetric::MemTotalBytes).value, 8.0e9);
    EXPECT_LE(*sample.value().at(GpuMetric::MemUsedBytes).value, *sample.value().at(GpuMetric::MemTotalBytes).value);
    EXPECT_GT(*sample.value().at(GpuMetric::PowerMw).value, 1000.0) << "board power is reported in milliwatts";
    // Every channel is either Ok-with-value or non-Ok-without-value.
    for (std::size_t i = 0; i < kGpuMetricCount; ++i) {
        const auto& v = sample.value().values[i];
        EXPECT_EQ(v.status == MetricStatus::Ok, v.value.has_value()) << gpuMetricId(static_cast<GpuMetric>(i));
    }
}

TEST(InventoryReal, NvmlSampleIsCheap) {
    const GpuInfo* g = findNvidia();
    ASSERT_NE(g, nullptr);
    ASSERT_TRUE(g->nvmlIndex.has_value());
    (void)service().nvml()->sample(*g->nvmlIndex);  // warm up
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    constexpr int kRuns = 10;
    for (int i = 0; i < kRuns; ++i) ASSERT_TRUE(service().nvml()->sample(*g->nvmlIndex));
    QueryPerformanceCounter(&b);
    const double msPerSample = 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart) / kRuns;
    RecordProperty("ms_per_sample", std::to_string(msPerSample));
    EXPECT_LT(msPerSample, 250.0) << "a 1 Hz sampler needs a sample well under its period";

    NvmlSampleOptions lean;
    lean.pcieThroughput = false;
    QueryPerformanceCounter(&a);
    for (int i = 0; i < kRuns; ++i) ASSERT_TRUE(service().nvml()->sample(*g->nvmlIndex, lean));
    QueryPerformanceCounter(&b);
    const double leanMs = 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(f.QuadPart) / kRuns;
    RecordProperty("ms_per_sample_without_pcie_throughput", std::to_string(leanMs));
    EXPECT_LT(leanMs, msPerSample) << "skipping the blocking PCIe throughput counters must make the sample cheaper";
}

TEST(InventoryReal, NvmlRuntimeIsLoadedFromTheDriverAndSignedByNvidia) {
    const auto rt = service().nvml()->runtime();
    EXPECT_EQ(rt.status, MetricStatus::Ok) << rt.reason;
    EXPECT_EQ(rt.signer.rfind("NVIDIA", 0), 0u) << rt.signer;
    EXPECT_FALSE(rt.driverVersion.empty());
    EXPECT_FALSE(rt.nvmlVersion.empty());
    EXPECT_GE(rt.deviceCount, 1u);
    EXPECT_NE(lowerCopy(rt.libraryPath).find("nvml.dll"), std::string::npos);
}

TEST(InventoryReal, CrossCheckAgainstNvidiaSmi) {
    auto output = runTool(L"nvidia-smi --query-gpu=name,driver_version,memory.total,pcie.link.gen.max,pcie.link.width.max,pci.bus_id --format=csv,noheader,nounits");
    if (!output || output->find(',') == std::string::npos) GTEST_SKIP() << "nvidia-smi is not available on this machine; the independent cross-check cannot run";
    const GpuInfo* g = findNvidia();
    ASSERT_NE(g, nullptr);

    // Pick the nvidia-smi row whose bus id equals ours (bus ids are the join key).
    std::stringstream lines(*output);
    std::string line;
    std::vector<std::string> row;
    while (std::getline(lines, line)) {
        auto cells = splitCsv(line);
        if (cells.size() < 6) continue;
        auto busId = parsePciBusId(cells[5]);
        if (busId && pciAdapterKey(*busId) == g->adapterKey) row = cells;
    }
    ASSERT_FALSE(row.empty()) << "no nvidia-smi row has PCI bus id " << g->adapterKey << "\n" << *output;

    EXPECT_EQ(row[0], g->name) << "product name";
    ASSERT_TRUE(g->driverVersion.hasValue());
    EXPECT_EQ(row[1], *g->driverVersion.value) << "driver version";

    const long long smiMiB = std::stoll(row[2]);
    // NVML total memory (static info) is what nvidia-smi prints; DXGI's dedicated figure excludes reserved memory.
    auto devices = service().nvml()->devices();
    const NvmlDeviceInfo* dev = nullptr;
    for (const auto& d : devices)
        if (d.index == *g->nvmlIndex) dev = &d;
    ASSERT_NE(dev, nullptr);
    ASSERT_TRUE(dev->totalMemoryBytes.hasValue());
    EXPECT_NEAR(static_cast<double>(*dev->totalMemoryBytes.value) / (1024.0 * 1024.0), static_cast<double>(smiMiB), 64.0) << "NVML total VRAM (MiB)";
    ASSERT_TRUE(g->dedicatedVramBytes.hasValue());
    const double dxgiMiB = static_cast<double>(*g->dedicatedVramBytes.value) / (1024.0 * 1024.0);
    EXPECT_LE(dxgiMiB, static_cast<double>(smiMiB) + 1.0);
    EXPECT_GE(dxgiMiB, static_cast<double>(smiMiB) * 0.95) << "DXGI dedicated VRAM may be smaller by the driver-reserved amount only";

    ASSERT_TRUE(dev->pcieGenerationMax.hasValue());
    ASSERT_TRUE(dev->pcieWidthMax.hasValue());
    EXPECT_EQ(std::to_string(*dev->pcieGenerationMax.value), row[3]) << "max PCIe generation";
    EXPECT_EQ(std::to_string(*dev->pcieWidthMax.value), row[4]) << "max PCIe width";
    ASSERT_TRUE(g->pcieMaximum.hasValue());
    EXPECT_EQ(*g->pcieMaximum.value, "Gen" + row[3] + " x" + row[4]);

    auto smiBus = parsePciBusId(row[5]);
    ASSERT_TRUE(smiBus);
    EXPECT_EQ(g->pciLocation.value, pciLocationString(*smiBus)) << "PCI bus id";
    ASSERT_TRUE(dev->pci.has_value());
    EXPECT_EQ(*dev->pci, *smiBus);
}

TEST(InventoryReal, RepositoryDriveMapsToAPhysicalNvmeDeviceWithLinkInfoOrAnExplicitStatus) {
    const std::filesystem::path here = std::filesystem::path(__FILE__).parent_path();
    StorageProbe probe;
    auto r = probe.describePath(here.wstring());
    ASSERT_TRUE(r) << r.error().userMessage;
    const StorageInfo& s = r.value();
    EXPECT_FALSE(s.volume.empty());
    EXPECT_EQ(s.volumeSpaceStatus, MetricStatus::Ok);
    EXPECT_GT(s.volumeTotalBytes.value, 0);
    EXPECT_GT(s.volumeFreeBytes.value, 0);
    EXPECT_LE(s.volumeFreeBytes.value, s.volumeTotalBytes.value);
    ASSERT_EQ(s.mappingStatus, MetricStatus::Ok) << s.mappingNote;
    ASSERT_TRUE(s.physicalDriveNumber.hasValue());
    ASSERT_TRUE(s.busType.hasValue()) << s.busType.reason;
    EXPECT_EQ(*s.busType.value, "NVMe");
    EXPECT_TRUE(s.deviceModel.hasValue()) << s.deviceModel.reason;
    EXPECT_TRUE(s.deviceCapacityBytes.hasValue()) << s.deviceCapacityBytes.reason;
    EXPECT_GT(*s.deviceCapacityBytes.value, s.volumeTotalBytes.value) << "the device is larger than the volume it holds";
    for (const auto* link : {&s.linkNegotiated, &s.linkMaximum}) {
        if (link->hasValue()) EXPECT_EQ(link->value->rfind("PCIe ", 0), 0u) << *link->value;
        else {
            EXPECT_NE(link->status, MetricStatus::Ok);
            EXPECT_FALSE(link->reason.empty()) << "a missing link value must say why";
        }
    }
    // On this host the CfgMgr32 properties are present, so the link must actually be reported (and not exceed the maximum).
    EXPECT_TRUE(s.linkNegotiated.hasValue()) << s.linkNegotiated.reason;
    EXPECT_TRUE(s.linkMaximum.hasValue()) << s.linkMaximum.reason;
}

TEST(InventoryReal, StorageMappingHandlesUnicodeAndLongPaths) {
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() / L"ludoris_inventory_\u00DCnic\u00F6de_\u4E2D\u6587";
    std::error_code ec;
    fs::create_directories(base, ec);
    ASSERT_FALSE(ec) << ec.message();
    StorageProbe probe;
    auto unicodeResult = probe.describePath(base.wstring());
    EXPECT_TRUE(unicodeResult) << (unicodeResult ? "" : unicodeResult.error().userMessage);
    if (unicodeResult) EXPECT_EQ(unicodeResult.value().mappingStatus, MetricStatus::Ok);

    // A path well beyond MAX_PATH on the same volume, created through the extended-length prefix.
    fs::path deep = base;
    while (deep.wstring().size() < 330) deep /= std::wstring(40, L'd');
    fs::create_directories(L"\\\\?\\" + deep.wstring(), ec);
    auto longResult = probe.describePath(deep.wstring());
    EXPECT_TRUE(longResult) << (longResult ? "" : longResult.error().userMessage);
    if (longResult && unicodeResult) {
        EXPECT_EQ(longResult.value().volume, unicodeResult.value().volume);
        EXPECT_EQ(longResult.value().physicalDriveNumber.value, unicodeResult.value().physicalDriveNumber.value);
    }
    fs::remove_all(L"\\\\?\\" + base.wstring(), ec);
}

TEST(InventoryReal, CapabilityRegistryHasEveryIdWithAStatusAndReason) {
    const auto reg = service().probeCapabilities();
    EXPECT_EQ(reg.all().size(), capabilityCatalog().size());
    for (const auto& t : capabilityCatalog()) {
        const Capability* c = reg.find(t.id);
        ASSERT_NE(c, nullptr) << t.id;
        EXPECT_FALSE(c->reason.empty()) << t.id;
        if (c->status != MetricStatus::Ok) EXPECT_FALSE(c->remediation.empty()) << t.id;
    }
}

TEST(InventoryReal, CapabilityStatusesMatchThisHostsKnownRights) {
    auto token = queryTokenFacts();
    ASSERT_TRUE(token);
    const auto reg = service().probeCapabilities();
    EXPECT_EQ(reg.find("adapter.nvidia_present")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("nvml.loaded")->status, MetricStatus::Ok) << reg.find("nvml.loaded")->reason;
    EXPECT_EQ(reg.find("nvml.utilization")->status, MetricStatus::Ok) << reg.find("nvml.utilization")->reason;
    EXPECT_EQ(reg.find("nvml.memory")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("nvml.temperature")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("nvml.clocks")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("nvml.power")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("smbios.memory_devices")->status, MetricStatus::Ok);
    EXPECT_EQ(reg.find("storage.link_info")->status, MetricStatus::Ok) << reg.find("storage.link_info")->reason;
    EXPECT_EQ(reg.find("pdh.gpu_engine")->status, MetricStatus::Ok) << reg.find("pdh.gpu_engine")->reason;
    EXPECT_EQ(reg.find("pdh.physical_disk")->status, MetricStatus::Ok) << reg.find("pdh.physical_disk")->reason;

    const bool rightsExpected = token.value().elevated || token.value().performanceLogUsersMember;
    if (!rightsExpected) {
        // This host's account is neither elevated nor in Performance Log Users.
        EXPECT_NE(reg.find("etw.realtime_rights")->status, MetricStatus::Ok);
        EXPECT_EQ(reg.find("etw.realtime_rights")->status, MetricStatus::Denied);
        EXPECT_NE(reg.find("frames.presentmon")->status, MetricStatus::Ok);
        EXPECT_NE(reg.find("etw.detailed_kernel")->status, MetricStatus::Ok);
    }
    EXPECT_EQ(token.value().elevated, reg.find("etw.detailed_kernel")->status == MetricStatus::Ok);
}

TEST(InventoryReal, PresentMonBinaryIsVerifiedWithoutBeingExecuted) {
    SystemCapabilityEnvironment env;
    const ProbeOutcome o = env.probePresentMonBinary();
    EXPECT_EQ(o.status, MetricStatus::Ok) << o.reason;
    EXPECT_NE(o.reason.find("Intel"), std::string::npos);
    EXPECT_NE(o.reason.find("not executed"), std::string::npos);
}

TEST(InventoryReal, SnapshotHasNoNumericZeroStandingInForAMissingValue) {
    const nlohmann::json j = snapshotToJson(snapshot());
    int measured = 0;
    walkNoValueWithoutOk(j, "", measured);
    EXPECT_GT(measured, 30);
    EXPECT_FALSE(j["memory"]["channelMode"]["value"].is_number());
    for (const auto& s : j["storage"]) {
        if (s["volumeSpaceStatus"] != "ok") EXPECT_TRUE(s["volumeTotalBytes"].is_null());
    }
    EXPECT_NE(j["memory"]["totalPhysical"], 0);
    for (const auto& gpu : j["gpus"]) EXPECT_FALSE(gpu.contains("nvmlUuid")) << "UUIDs are internal only";
    for (const auto& [id, status] : j["capabilityStatuses"].items()) EXPECT_TRUE(status.is_string()) << id;
}

TEST(InventoryReal, SnapshotRecordsHagsAndSourcesAsConfounders) {
    const auto& s = snapshot();
    EXPECT_TRUE(s.driverVersions.count("os.hardware_accelerated_gpu_scheduling"));
    EXPECT_FALSE(s.freshnessNote.empty());
    EXPECT_FALSE(s.osBuild.empty());
    EXPECT_EQ(s.osBuild.rfind("10.0.", 0), 0u);
    ASSERT_FALSE(s.displays.empty());
    EXPECT_GT(s.displays[0].width, 0);
    EXPECT_TRUE(s.displays[0].refreshHz.hasValue());
    EXPECT_NE(s.displays[0].refreshHz.reason.find("/"), std::string::npos) << "refresh is derived from the exact rational";
}

TEST(InventoryReal, SystemNvmlDllCarriesAValidNvidiaSignature) {
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    ASSERT_GT(n, 0u);
    auto sig = verifyEmbeddedSignature(std::wstring(sys, n) + L"\\nvml.dll");
    ASSERT_TRUE(sig);
    EXPECT_TRUE(sig.value().trusted) << sig.value().detail;
    EXPECT_TRUE(signerMatches(sig.value().signer, "NVIDIA")) << sig.value().signer;
}
