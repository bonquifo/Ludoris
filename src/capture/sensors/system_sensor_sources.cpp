// Real OS sources for the sensor sampler: Win32 counters, PDH (physical disk, GPU Engine, GPU Process Memory, GPU Adapter
// Memory) and NVML through the inventory. Everything here is read-only and runs under the caller's token: PDH needs no rights
// for these counter sets (confirmed on the development host as a non-elevated administrator; a Windows that refuses access
// surfaces as a Denied status, never a retry loop), GetProcessTimes / GetProcessMemoryInfo / GetProcessIoCounters need only
// PROCESS_QUERY_LIMITED_INFORMATION, and NVML board queries need no rights.
#include "../../inventory/hardware_service.h"
#include "../../inventory/storage_probe.h"
#include "../../platform/text.h"
#include "../../platform/win_handle.h"
#include "sensor_sampler.h"

#include <windows.h>
#include <tlhelp32.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>

#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")

namespace ludoris::capture {

namespace {

std::string hex32(unsigned long v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%08lX", v);
    return b;
}

std::string toNarrow(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (const wchar_t c : w) out.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?');
    return out;
}

std::wstring toWide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

MetricStatus statusFromWin32(DWORD err) {
    switch (err) {
        case ERROR_ACCESS_DENIED:
        case ERROR_PRIVILEGE_NOT_HELD:
            return MetricStatus::Denied;
        case ERROR_NOT_SUPPORTED:
        case ERROR_INVALID_FUNCTION:
            return MetricStatus::Unsupported;
        default:
            return MetricStatus::Invalid;
    }
}

std::string winErr(const char* api, DWORD err) { return std::string(api) + " failed with Windows error " + std::to_string(err); }

// ---- PDH helpers ---------------------------------------------------------------------------------------------------------------

struct Expansion {
    MetricStatus status = MetricStatus::Ok;
    std::string reason;
    std::vector<std::wstring> paths;
};

Expansion statusFromPdh(PDH_STATUS st, const std::string& label) {
    Expansion e;
    if (st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_OBJECT) || st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_COUNTER)) {
        e.status = MetricStatus::Unsupported;
        e.reason = "the Windows counter '" + label + "' does not exist on this system (" + hex32(static_cast<unsigned long>(st)) + ")";
    } else if (st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED)) {
        e.status = MetricStatus::Denied;
        e.reason = "Windows denied this process access to the counter '" + label + "'";
    } else {
        e.status = MetricStatus::Invalid;
        e.reason = "PDH failed for '" + label + "' (" + hex32(static_cast<unsigned long>(st)) + ")";
    }
    return e;
}

std::vector<std::wstring> splitMultiSz(const std::vector<wchar_t>& buf) {
    std::vector<std::wstring> out;
    std::size_t i = 0;
    while (i < buf.size() && buf[i] != L'\0') {
        std::size_t j = i;
        while (j < buf.size() && buf[j] != L'\0') ++j;
        out.emplace_back(buf.data() + i, j - i);
        i = j + 1;
    }
    return out;
}

Expansion expandOnce(const std::wstring& path, const std::string& label) {
    Expansion e;
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD len = 0;
        PDH_STATUS st = PdhExpandWildCardPathW(nullptr, path.c_str(), nullptr, &len, 0);
        if (st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_INSTANCE)) return e;   // the object exists, nothing matches right now
        if (st != static_cast<PDH_STATUS>(PDH_MORE_DATA) && st != ERROR_SUCCESS) return statusFromPdh(st, label);
        if (len <= 1) return e;
        std::vector<wchar_t> buf(static_cast<std::size_t>(len) + 16, L'\0');
        DWORD cap = static_cast<DWORD>(buf.size());
        st = PdhExpandWildCardPathW(nullptr, path.c_str(), buf.data(), &cap, 0);
        if (st == static_cast<PDH_STATUS>(PDH_MORE_DATA)) continue;   // the list grew between the two calls
        if (st == static_cast<PDH_STATUS>(PDH_CSTATUS_NO_INSTANCE)) return e;
        if (st != ERROR_SUCCESS) return statusFromPdh(st, label);
        e.paths = splitMultiSz(buf);
        return e;
    }
    e.status = MetricStatus::Invalid;
    e.reason = "the instance list of '" + label + "' kept changing while it was being read";
    return e;
}

// Instance names are expanded with the English object and counter names first. On a Windows with another display language
// PDH reports NO_OBJECT; the localized names are then looked up through PdhAddEnglishCounter + PdhGetCounterInfo (not exercised on
// the English development host).
Expansion expandEnglish(const std::wstring& object, const std::wstring& instancePattern, const std::wstring& counter) {
    const std::string label = toNarrow(object) + " / " + toNarrow(counter);
    Expansion e = expandOnce(L"\\" + object + L"(" + instancePattern + L")\\" + counter, label);
    if (e.status != MetricStatus::Unsupported) return e;

    PDH_HQUERY q = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS) return e;
    std::wstring localized;
    PDH_HCOUNTER c = nullptr;
    if (PdhAddEnglishCounterW(q, (L"\\" + object + L"(*)\\" + counter).c_str(), 0, &c) == ERROR_SUCCESS) {
        DWORD size = 0;
        if (PdhGetCounterInfoW(c, FALSE, &size, nullptr) == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
            std::vector<unsigned char> raw(size);
            auto* info = reinterpret_cast<PDH_COUNTER_INFO_W*>(raw.data());
            if (PdhGetCounterInfoW(c, FALSE, &size, info) == ERROR_SUCCESS && info->CounterPath.szObjectName && info->CounterPath.szCounterName)
                localized = std::wstring(L"\\") + info->CounterPath.szObjectName + L"(" + instancePattern + L")\\" + info->CounterPath.szCounterName;
        }
    }
    PdhCloseQuery(q);
    if (localized.empty()) return e;
    return expandOnce(localized, label + " (localized)");
}

std::string instanceOfPath(const std::wstring& path) {
    const auto open = path.find(L'(');
    const auto close = path.rfind(L")\\");
    if (open == std::wstring::npos || close == std::wstring::npos || close <= open) return {};
    return toNarrow(path.substr(open + 1, close - open - 1));
}

struct TrackedCounter {
    PDH_HCOUNTER handle = nullptr;
    std::string instance;
    int collections = 0;   // collections this counter has been part of; rate counters need two
};

Measured<double> readCounter(const TrackedCounter& c) {
    PDH_FMT_COUNTERVALUE v{};
    DWORD type = 0;
    const PDH_STATUS st = PdhGetFormattedCounterValue(c.handle, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &type, &v);
    if (st == ERROR_SUCCESS && (v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA)) return Measured<double>::ok(v.doubleValue);
    if (c.collections < 2) return Measured<double>::missing(MetricStatus::NotCollected, "priming: the counter needs two collections to produce a rate");
    if (st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED)) return Measured<double>::missing(MetricStatus::Denied, "Windows denied access to the counter instance");
    const DWORD code = st == ERROR_SUCCESS ? v.CStatus : static_cast<DWORD>(st);
    if (code == PDH_CSTATUS_NO_INSTANCE || code == PDH_CSTATUS_INVALID_DATA || code == static_cast<DWORD>(PDH_INVALID_DATA))
        return Measured<double>::missing(MetricStatus::Lost, "the counter instance disappeared or has no data (" + hex32(code) + ")");
    return Measured<double>::missing(MetricStatus::Invalid, "PDH returned an unusable value (" + hex32(code) + ")");
}

// One wildcard counter set that follows instances as they appear and vanish.
struct CounterGroup {
    std::wstring object;
    std::wstring counter;
    std::wstring instancePattern;   // e.g. L"pid_1234_*"
    MetricStatus status = MetricStatus::NotCollected;
    std::string reason = "not expanded yet";
    std::map<std::wstring, TrackedCounter> counters;   // keyed by the expanded path
};

class PdhSession {
public:
    PdhSession() {
        if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) query_ = nullptr;
    }
    ~PdhSession() { close(); }
    PdhSession(const PdhSession&) = delete;
    PdhSession& operator=(const PdhSession&) = delete;

    bool valid() const { return query_ != nullptr; }
    void close() {
        if (query_) PdhCloseQuery(query_);   // releases every counter handle of the query
        query_ = nullptr;
    }

    // Adds new instances, drops vanished ones. On a failed expansion the counters already tracked stay (a transient error
    // must not throw away their history).
    void reconcile(CounterGroup& g) {
        const Expansion e = expandEnglish(g.object, g.instancePattern, g.counter);
        if (e.status != MetricStatus::Ok) {
            if (g.counters.empty()) {
                g.status = e.status;
                g.reason = e.reason;
            }
            return;
        }
        g.status = MetricStatus::Ok;
        g.reason.clear();
        std::map<std::wstring, bool> present;
        for (const auto& p : e.paths) present[p] = true;
        for (auto it = g.counters.begin(); it != g.counters.end();) {
            if (!present.contains(it->first)) {
                PdhRemoveCounter(it->second.handle);
                it = g.counters.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& p : e.paths) {
            if (g.counters.contains(p)) continue;
            PDH_HCOUNTER h = nullptr;
            if (PdhAddCounterW(query_, p.c_str(), 0, &h) != ERROR_SUCCESS) continue;
            TrackedCounter t;
            t.handle = h;
            t.instance = instanceOfPath(p);
            g.counters.emplace(p, std::move(t));
        }
    }

    // An exact English path (instance already known), e.g. one physical disk counter.
    bool addEnglish(const std::wstring& path, TrackedCounter& out, std::string& failure) {
        PDH_HCOUNTER h = nullptr;
        const PDH_STATUS st = PdhAddEnglishCounterW(query_, path.c_str(), 0, &h);
        if (st != ERROR_SUCCESS) {
            failure = statusFromPdh(st, toNarrow(path)).reason;
            return false;
        }
        out.handle = h;
        return true;
    }

    // Returns the PDH collection status; every tracked counter's `collections` is advanced by the caller on success.
    PDH_STATUS collect() { return PdhCollectQueryData(query_); }

private:
    PDH_HQUERY query_ = nullptr;
};

PdhGroup readGroup(CounterGroup& g) {
    PdhGroup out;
    out.status = g.status;
    out.reason = g.reason;
    if (g.status != MetricStatus::Ok) return out;
    out.items.reserve(g.counters.size());
    for (auto& [path, t] : g.counters) out.items.push_back(PdhInstanceValue{t.instance, readCounter(t)});
    return out;
}

constexpr std::size_t kMaxTrackedThreads = 512;
constexpr int kNameReads = 3;   // threads often name themselves shortly after starting

// Listing a process's threads copies every thread on the system (about 70 ms with 12,000 of them), so it is done rarely;
// each tick only reads the times of the threads already held.
constexpr auto kThreadListEvery = std::chrono::seconds(30);
constexpr auto kThreadListSoonest = std::chrono::seconds(10);
constexpr std::uint64_t kUnaccountedCpu100ns = 500'000;   // 50 ms of processor time that no held thread explains
// The address space and thread count change slowly, and reading them makes Windows gather every process.
constexpr auto kProcessCountersEvery = std::chrono::seconds(10);

// ---- the sources ---------------------------------------------------------------------------------------------------------------

class SystemSensorSources final : public ISensorSources {
public:
    SystemSensorSources(std::shared_ptr<inventory::INvmlProvider> nvml, std::function<Result<std::vector<GpuInfo>>()> listAdapters)
        : nvml_(std::move(nvml)), listAdapters_(std::move(listAdapters)) {}
    ~SystemSensorSources() override { close(); }

    SensorTargetInfo open(const SensorTarget& target) override {
        close();
        target_ = target;
        SensorTargetInfo info;
        logical_ = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);

        // Adapters (LUID <-> adapter key <-> NVML device).
        info.selected = Measured<AdapterIdentity>::missing(MetricStatus::NotCollected, "the adapter list was not read");
        nvmlIndex_.reset();
        nvmlReason_ = "the selected adapter is unknown";
        nvmlStatus_ = MetricStatus::NotCollected;
        if (!listAdapters_) {
            info.selected = Measured<AdapterIdentity>::missing(MetricStatus::Unsupported, "no adapter inventory was provided to the sensor sampler");
        } else {
            const auto adapters = listAdapters_();
            if (!adapters) {
                info.selected = Measured<AdapterIdentity>::missing(MetricStatus::Invalid, "the adapter inventory failed: " + adapters.error().userMessage);
            } else {
                for (const auto& g : adapters.value()) {
                    if (g.isSoftware) continue;
                    AdapterIdentity id;
                    id.adapterKey = g.adapterKey;
                    id.luid = canonicalLuid(g.luid).value_or(g.luid);
                    id.name = g.name;
                    id.vendorId = g.vendorId;
                    id.isNvidia = g.isNvidia;
                    info.adapters.push_back(id);
                    if (g.adapterKey != target.adapterKey) continue;
                    info.selected = Measured<AdapterIdentity>::ok(id);
                    if (!g.isNvidia) {
                        nvmlStatus_ = MetricStatus::Unsupported;
                        nvmlReason_ = "the selected adapter is not an NVIDIA device, so NVML does not apply";
                    } else if (g.nvmlIndex) {
                        nvmlIndex_ = *g.nvmlIndex;
                    } else {
                        nvmlStatus_ = g.mappingQuality == AdapterMappingQuality::Ambiguous ? MetricStatus::Ambiguous : MetricStatus::Unsupported;
                        nvmlReason_ = "the selected adapter has no NVML device mapping (" + std::string(g.mappingNote.empty() ? "no mapping note" : g.mappingNote) + ")";
                    }
                }
                if (!info.selected.hasValue() && info.selected.status == MetricStatus::NotCollected)
                    info.selected = Measured<AdapterIdentity>::missing(MetricStatus::Lost, "no adapter with key '" + target.adapterKey + "' is present now");
            }
        }
        selectedLuid_ = info.selected.hasValue() ? info.selected.value->luid : std::string();

        // Volume of the process image -> physical disk.
        info.diskNumber = Measured<int>::missing(MetricStatus::Ambiguous, "the process image path could not be read");
        std::wstring image(1024, L'\0');
        DWORD n = static_cast<DWORD>(image.size());
        if (target.processHandle && QueryFullProcessImageNameW(target.processHandle, 0, image.data(), &n)) {
            image.resize(n);
            inventory::StorageProbe probe;
            const auto described = probe.describePath(image);
            if (!described) {
                info.diskNumber = Measured<int>::missing(MetricStatus::Ambiguous, "the disk behind the process image could not be determined: " + described.error().userMessage);
            } else {
                info.volume = described.value().volume;
                if (described.value().physicalDriveNumber.hasValue()) {
                    info.diskNumber = Measured<int>::ok(*described.value().physicalDriveNumber.value);
                } else {
                    const std::string why = described.value().mappingNote.empty() ? described.value().physicalDriveNumber.reason : described.value().mappingNote;
                    info.diskNumber = Measured<int>::missing(MetricStatus::Ambiguous, "the volume does not map to exactly one physical disk: " + why);
                }
            }
        } else if (target.processHandle) {
            info.diskNumber = Measured<int>::missing(MetricStatus::Ambiguous, winErr("QueryFullProcessImageNameW", GetLastError()));
        }

        // PDH: one query, counters added per group.
        pdh_ = std::make_unique<PdhSession>();
        engine_ = CounterGroup{L"GPU Engine", L"Utilization Percentage", L"pid_" + std::to_wstring(target.pid) + L"_*"};
        procDedicated_ = CounterGroup{L"GPU Process Memory", L"Dedicated Usage", L"pid_" + std::to_wstring(target.pid) + L"_*"};
        procShared_ = CounterGroup{L"GPU Process Memory", L"Shared Usage", L"pid_" + std::to_wstring(target.pid) + L"_*"};
        first_ = true;
        expansions_ = 0;
        coreBusy_ = CounterGroup{L"Processor Information", L"% Processor Time", L"*"};
        corePerformance_ = CounterGroup{L"Processor Information", L"% Processor Performance", L"*"};
        energy_ = CounterGroup{L"Energy Meter", L"Power", L"*"};
        threads_.clear();
        deniedThreads_.clear();
        threadsListed_.reset();
        lastProcessCpu_.reset();
        threadsUnexplained_ = false;
        listedUnreported_ = false;
        diskReady_ = false;
        for (auto& d : disk_) d = TrackedCounter{};
        const bool haveAdapter = !selectedLuid_.empty();
        const std::wstring luidPattern = haveAdapter ? L"luid_" + toWide(pdhLuidToken(selectedLuid_)) + L"_*" : std::wstring();
        adapterDedicated_ = CounterGroup{L"GPU Adapter Memory", L"Dedicated Usage", luidPattern};
        adapterShared_ = CounterGroup{L"GPU Adapter Memory", L"Shared Usage", luidPattern};
        if (!haveAdapter) {
            adapterDedicated_.status = adapterShared_.status = MetricStatus::NotCollected;
            adapterDedicated_.reason = adapterShared_.reason = "the selected adapter's LUID is unknown";
        }
        pdhFailure_.clear();
        if (!pdh_->valid()) {
            pdhFailure_ = "PdhOpenQuery failed";
        } else if (info.diskNumber.hasValue()) {
            setupDisk(*info.diskNumber.value);
        }
        openProcessCounters();
        info_ = info;
        return info;
    }

    void close() override {
        pdh_.reset();   // PdhCloseQuery inside releases every counter
        engine_.counters.clear();
        procDedicated_.counters.clear();
        procShared_.counters.clear();
        adapterDedicated_.counters.clear();
        adapterShared_.counters.clear();
        processQuery_.reset();
        processVirtual_ = TrackedCounter{};
        processThreads_ = TrackedCounter{};
        coreBusy_.counters.clear();
        corePerformance_.counters.clear();
        energy_.counters.clear();
        threads_.clear();
        diskReady_ = false;
    }

    unsigned logicalProcessorCount() override { return logical_; }

    Measured<ProcessCpuTimes> processCpu() override {
        if (const auto gone = exitedReason()) return Measured<ProcessCpuTimes>::missing(MetricStatus::Lost, *gone);
        FILETIME c, e, k, u;
        if (!target_.processHandle || !GetProcessTimes(target_.processHandle, &c, &e, &k, &u)) {
            const DWORD err = GetLastError();
            return Measured<ProcessCpuTimes>::missing(statusFromWin32(err), winErr("GetProcessTimes", err));
        }
        return Measured<ProcessCpuTimes>::ok({toU64(k), toU64(u)});
    }

    Measured<SystemCpuTimes> systemCpu() override {
        FILETIME idle, k, u;
        if (!GetSystemTimes(&idle, &k, &u)) {
            const DWORD err = GetLastError();
            return Measured<SystemCpuTimes>::missing(statusFromWin32(err), winErr("GetSystemTimes", err));
        }
        return Measured<SystemCpuTimes>::ok({toU64(idle), toU64(k), toU64(u)});
    }

    Measured<ProcessMemoryCounters> processMemory() override {
        if (const auto gone = exitedReason()) return Measured<ProcessMemoryCounters>::missing(MetricStatus::Lost, *gone);
        if (!target_.processHandle) return Measured<ProcessMemoryCounters>::missing(MetricStatus::NotCollected, "no process handle");
        PROCESS_MEMORY_COUNTERS_EX2 ex2{};
        ex2.cb = sizeof(ex2);
        if (K32GetProcessMemoryInfo(target_.processHandle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&ex2), sizeof(ex2)))
            return Measured<ProcessMemoryCounters>::ok({ex2.WorkingSetSize, ex2.PrivateUsage, ex2.PageFaultCount});
        PROCESS_MEMORY_COUNTERS_EX ex{};
        ex.cb = sizeof(ex);
        if (K32GetProcessMemoryInfo(target_.processHandle, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&ex), sizeof(ex)))
            return Measured<ProcessMemoryCounters>::ok({ex.WorkingSetSize, ex.PrivateUsage, ex.PageFaultCount});
        const DWORD err = GetLastError();
        return Measured<ProcessMemoryCounters>::missing(statusFromWin32(err), winErr("GetProcessMemoryInfo", err));
    }

    Measured<SystemMemoryCounters> systemMemory() override {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        PERFORMANCE_INFORMATION pi{};
        pi.cb = sizeof(pi);
        if (!GlobalMemoryStatusEx(&ms)) {
            const DWORD err = GetLastError();
            return Measured<SystemMemoryCounters>::missing(statusFromWin32(err), winErr("GlobalMemoryStatusEx", err));
        }
        if (!K32GetPerformanceInfo(&pi, sizeof(pi))) {
            const DWORD err = GetLastError();
            return Measured<SystemMemoryCounters>::missing(statusFromWin32(err), winErr("GetPerformanceInfo", err));
        }
        const std::uint64_t page = pi.PageSize;
        return Measured<SystemMemoryCounters>::ok({ms.ullAvailPhys, static_cast<std::uint64_t>(pi.CommitTotal) * page, static_cast<std::uint64_t>(pi.CommitLimit) * page});
    }

    Measured<ProcessIoTotals> processIo() override {
        if (const auto gone = exitedReason()) return Measured<ProcessIoTotals>::missing(MetricStatus::Lost, *gone);
        IO_COUNTERS io{};
        if (!target_.processHandle || !GetProcessIoCounters(target_.processHandle, &io)) {
            const DWORD err = GetLastError();
            return Measured<ProcessIoTotals>::missing(statusFromWin32(err), winErr("GetProcessIoCounters", err) + (err == ERROR_ACCESS_DENIED ? " (the process is protected)" : ""));
        }
        return Measured<ProcessIoTotals>::ok({io.ReadTransferCount, io.WriteTransferCount});
    }

    Measured<inventory::NvmlSample> gpuDevice(bool pcieThroughput) override {
        if (!nvmlIndex_) return Measured<inventory::NvmlSample>::missing(nvmlStatus_, nvmlReason_);
        if (!nvml_) return Measured<inventory::NvmlSample>::missing(MetricStatus::Unsupported, "no NVML provider was given to the sensor sampler");
        inventory::NvmlSampleOptions opt;
        opt.pcieThroughput = pcieThroughput;
        auto s = nvml_->sample(*nvmlIndex_, opt);
        if (!s) {
            const MetricStatus st = s.error().code == ErrorCode::Unavailable ? MetricStatus::Unsupported : MetricStatus::Invalid;
            return Measured<inventory::NvmlSample>::missing(st, s.error().userMessage);
        }
        return Measured<inventory::NvmlSample>::ok(std::move(s).value());
    }

    PdhSnapshot readPdh(bool reexpandInstances) override {
        PdhSnapshot snap;
        const auto unavailable = [&](const std::string& why) {
            PdhGroup g;
            g.status = MetricStatus::Invalid;
            g.reason = why;
            snap.gpuEngine = snap.gpuProcessDedicated = snap.gpuProcessShared = snap.gpuAdapterDedicated = snap.gpuAdapterShared = g;
            const auto bad = Measured<double>::missing(MetricStatus::Invalid, why);
            snap.disk = DiskPdhReading{bad, bad, bad, bad};
            return snap;
        };
        if (!pdh_ || !pdh_->valid()) return unavailable(pdhFailure_.empty() ? "the PDH query is not open" : pdhFailure_);
        const auto gone = exitedReason();
        const bool expand = reexpandInstances || first_;
        first_ = false;
        if (expand) {
            ++expansions_;
            if (!gone) {
                pdh_->reconcile(engine_);
                pdh_->reconcile(procDedicated_);
                pdh_->reconcile(procShared_);
            }
            pdh_->reconcile(coreBusy_);
            pdh_->reconcile(corePerformance_);
            pdh_->reconcile(energy_);
            if (!selectedLuid_.empty()) {
                pdh_->reconcile(adapterDedicated_);
                pdh_->reconcile(adapterShared_);
            }
        }

        const PDH_STATUS st = pdh_->collect();
        const bool noData = st == static_cast<PDH_STATUS>(PDH_NO_DATA);   // a query without counters
        const bool collected = st == ERROR_SUCCESS;
        if (collected) {
            for (auto* g : {&engine_, &procDedicated_, &procShared_, &adapterDedicated_, &adapterShared_, &coreBusy_, &corePerformance_,
                            &energy_})
                for (auto& [path, t] : g->counters) ++t.collections;
            if (diskReady_)
                for (auto& d : disk_) ++d.collections;
        }
        if (!collected && !noData) {
            PdhGroup g;
            g.status = st == static_cast<PDH_STATUS>(PDH_ACCESS_DENIED) ? MetricStatus::Denied : MetricStatus::Invalid;
            g.reason = "PdhCollectQueryData failed (" + hex32(static_cast<unsigned long>(st)) + ")";
            snap.gpuEngine = snap.gpuProcessDedicated = snap.gpuProcessShared = snap.gpuAdapterDedicated = snap.gpuAdapterShared = g;
        } else {
            if (gone) {
                PdhGroup g;
                g.status = MetricStatus::Lost;
                g.reason = *gone;
                snap.gpuEngine = snap.gpuProcessDedicated = snap.gpuProcessShared = g;
            } else {
                snap.gpuEngine = readGroup(engine_);
                snap.gpuProcessDedicated = readGroup(procDedicated_);
                snap.gpuProcessShared = readGroup(procShared_);
            }
            snap.gpuAdapterDedicated = readGroup(adapterDedicated_);
            snap.gpuAdapterShared = readGroup(adapterShared_);
        }
        snap.instancesExpanded = expansions_;
        snap.disk = readDisk(collected || noData);
        readProcessAndCores(snap, collected, gone);
        return snap;
    }

    void primeThreads() override {
        const auto primed = threads();
        listedUnreported_ = primed && primed->hasValue();
    }

    std::optional<Measured<ThreadsReading>> threads() override {
        if (const auto gone = exitedReason()) return Measured<ThreadsReading>::missing(MetricStatus::Lost, *gone);
        const auto now = std::chrono::steady_clock::now();
        bool listed = false;
        std::set<DWORD> started;
        if (!threadsListed_ || now - *threadsListed_ >= kThreadListEvery ||
            (threadsUnexplained_ && now - *threadsListed_ >= kThreadListSoonest)) {
            std::set<DWORD> ids;
            if (const DWORD err = listThreads(ids); err != ERROR_SUCCESS)
                return Measured<ThreadsReading>::missing(statusFromWin32(err), winErr("CreateToolhelp32Snapshot", err));
            threadsListed_ = now;
            threadsUnexplained_ = false;
            listed = true;
            threadsInProcess_ = static_cast<int>(ids.size());
            for (auto it = threads_.begin(); it != threads_.end();) {
                if (!ids.contains(it->first)) it = threads_.erase(it);
                else ++it;
            }
            for (const DWORD tid : ids)
                if (!threads_.contains(tid) && !deniedThreads_.contains(tid)) started.insert(tid);
        }

        ThreadsReading reading;
        reading.listed = listed || listedUnreported_;
        listedUnreported_ = false;
        for (const DWORD tid : started) {
            if (threads_.size() >= kMaxTrackedThreads) {
                reading.truncated = true;
                break;
            }
            UniqueHandle handle(OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid));
            if (!handle) {
                if (GetLastError() == ERROR_ACCESS_DENIED) deniedThreads_.insert(tid);   // counted once, never retried
                continue;
            }
            threads_.emplace(tid, TrackedThread{std::move(handle), {}, 0, std::nullopt});
        }

        std::uint64_t explained = 0;
        for (auto it = threads_.begin(); it != threads_.end();) {
            TrackedThread& thread = it->second;
            DWORD code = 0;   // a finished thread is let go; its id may be given to a new one
            FILETIME created, exited, kernel, user;
            const bool finished = GetExitCodeThread(thread.handle.get(), &code) && code != STILL_ACTIVE;
            if (!GetThreadTimes(thread.handle.get(), &created, &exited, &kernel, &user)) {
                ++it;
                continue;
            }
            const std::uint64_t cpu = toU64(kernel) + toU64(user);
            if (thread.lastCpu && cpu >= *thread.lastCpu) explained += cpu - *thread.lastCpu;
            thread.lastCpu = cpu;
            if (finished) {
                it = threads_.erase(it);
                continue;
            }
            if (thread.name.empty() && thread.nameReads < kNameReads) {
                ++thread.nameReads;
                PWSTR description = nullptr;
                if (SUCCEEDED(GetThreadDescription(thread.handle.get(), &description)) && description) {
                    thread.name = sanitizeName(description);
                    LocalFree(description);
                }
            }
            reading.threads.push_back(ThreadReading{it->first, toU64(created), cpu, thread.name});
            ++it;
        }
        noteUnexplained(explained);
        reading.total = threadsInProcess_;
        reading.denied = static_cast<int>(deniedThreads_.size());
        return Measured<ThreadsReading>::ok(std::move(reading));
    }

    nlohmann::json describe() const override {
        nlohmann::json j = nlohmann::json::object();
        j["logical_processors"] = logical_;
        j["process_memory_counters"] = "PROCESS_MEMORY_COUNTERS_EX2 with PROCESS_MEMORY_COUNTERS_EX fallback";
        j["pdh_counter_sets"] = {"GPU Engine", "GPU Process Memory", "GPU Adapter Memory", "PhysicalDisk", "Process V2",
                                 "Processor Information", "Energy Meter"};
        j["pdh_expansions"] = expansions_;
        j["nvml_device_index"] = nvmlIndex_ ? nlohmann::json(*nvmlIndex_) : nlohmann::json(nullptr);
        j["disk_number"] = info_.diskNumber.hasValue() ? nlohmann::json(*info_.diskNumber.value) : nlohmann::json(nullptr);
        j["volume"] = info_.volume;
        return j;
    }

private:
    struct TrackedThread {
        UniqueHandle handle;
        std::string name;
        int nameReads = 0;
        std::optional<std::uint64_t> lastCpu;
    };

    DWORD listThreads(std::set<DWORD>& ids) const {
        const UniqueHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));   // lists thread ids only
        if (!snapshot) return GetLastError();
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        for (BOOL more = Thread32First(snapshot.get(), &entry); more; more = Thread32Next(snapshot.get(), &entry))
            if (entry.th32OwnerProcessID == target_.pid) ids.insert(entry.th32ThreadID);
        return ERROR_SUCCESS;
    }

    // Processor time of the process that the held threads do not account for means there are threads not yet listed.
    void noteUnexplained(std::uint64_t explained) {
        FILETIME c, e, k, u;
        if (!target_.processHandle || !GetProcessTimes(target_.processHandle, &c, &e, &k, &u)) return;
        const std::uint64_t total = toU64(k) + toU64(u);
        if (lastProcessCpu_ && total > *lastProcessCpu_) {
            const std::uint64_t used = total - *lastProcessCpu_;
            if (used > explained && used - explained > kUnaccountedCpu100ns && used - explained > used / 5) threadsUnexplained_ = true;
        }
        lastProcessCpu_ = total;
    }

    // One counter of this process by its exact instance name: a wildcard expansion here costs hundreds of milliseconds.
    void openProcessCounters() {
        processCountersAt_.reset();
        processCountersFailure_.clear();
        processVirtual_ = TrackedCounter{};
        processThreads_ = TrackedCounter{};
        processQuery_ = std::make_unique<PdhSession>();
        std::wstring image(1024, L'\0');
        DWORD length = static_cast<DWORD>(image.size());
        if (!processQuery_->valid() || !target_.processHandle ||
            !QueryFullProcessImageNameW(target_.processHandle, 0, image.data(), &length)) {
            processCountersFailure_ = "the process counters could not be opened";
            return;
        }
        image.resize(length);
        std::wstring name = image.substr(image.find_last_of(L'\\') + 1);
        if (const auto dot = name.rfind(L'.'); dot != std::wstring::npos) name.erase(dot);
        for (auto& ch : name) {   // the characters PDH does not allow in an instance name
            if (ch == L'(') ch = L'[';
            else if (ch == L')') ch = L']';
            else if (ch == L'#' || ch == L'\\' || ch == L'/') ch = L'_';
        }
        const std::wstring prefix = L"\\Process V2(" + name + L":" + std::to_wstring(target_.pid) + L")\\";
        std::string failure;
        if (!processQuery_->addEnglish(prefix + L"Virtual Bytes", processVirtual_, failure) ||
            !processQuery_->addEnglish(prefix + L"Thread Count", processThreads_, failure))
            processCountersFailure_ = failure;
    }

    // The processor packages' power, in watts (the counter is in milliwatts). Instances are named RAPL_Package<n>_PKG.
    void readPackagePower(PdhSnapshot& snap) {
        double milliwatts = 0;
        int packages = 0;
        std::optional<Measured<double>> missing;
        for (auto& [path, t] : energy_.counters) {
            if (!t.instance.ends_with("_PKG")) continue;
            const Measured<double> value = readCounter(t);
            if (value.hasValue()) {
                milliwatts += *value.value;
                ++packages;
            } else {
                missing = value;
            }
        }
        if (missing) snap.cpuPackagePowerWatts = missing;
        else if (packages > 0) snap.cpuPackagePowerWatts = Measured<double>::ok(milliwatts / 1000.0);
    }

    void readProcessAndCores(PdhSnapshot& snap, bool collected, const std::optional<std::string>& gone) {
        readProcessCounters(snap, gone);
        if (collected && energy_.status == MetricStatus::Ok) readPackagePower(snap);
        if (!collected || coreBusy_.status != MetricStatus::Ok) return;
        std::map<std::string, CoreReading> cores;
        for (auto& [path, t] : coreBusy_.counters) {
            if (t.instance.find("_Total") != std::string::npos) continue;
            cores[t.instance].instance = t.instance;
            cores[t.instance].busyPercent = readCounter(t);
        }
        for (auto& [path, t] : corePerformance_.counters) {
            const auto it = cores.find(t.instance);
            if (it != cores.end()) it->second.performancePercent = readCounter(t);
        }
        for (auto& [name, core] : cores) snap.cores.push_back(std::move(core));
    }

    // Filled only on the ticks that read them, so that no value is repeated as if it were new.
    void readProcessCounters(PdhSnapshot& snap, const std::optional<std::string>& gone) {
        const auto now = std::chrono::steady_clock::now();
        if (processCountersAt_ && now - *processCountersAt_ < kProcessCountersEvery) return;
        processCountersAt_ = now;
        const auto all = [&](MetricStatus st, const std::string& why) {
            const auto bad = Measured<double>::missing(st, why);
            snap.process = ProcessCounterReading{bad, bad, bad};
        };
        if (gone) return all(MetricStatus::Lost, *gone);
        if (!processCountersFailure_.empty()) return all(MetricStatus::NotCollected, processCountersFailure_);
        const bool collected = processQuery_ && processQuery_->collect() == ERROR_SUCCESS;
        ++processVirtual_.collections;
        ++processThreads_.collections;
        const auto counter = [&](const TrackedCounter& c) {
            if (!collected) return Measured<double>::missing(MetricStatus::NotCollected, "Windows lists no instance for this process yet");
            // These are plain counts, valid from the first collection.
            return readCounter(TrackedCounter{c.handle, c.instance, 2});
        };
        DWORD handles = 0;
        Measured<double> handleCount = Measured<double>::missing(MetricStatus::NotCollected, "no process handle");
        if (target_.processHandle && GetProcessHandleCount(target_.processHandle, &handles))
            handleCount = Measured<double>::ok(static_cast<double>(handles));
        snap.process = ProcessCounterReading{counter(processVirtual_), counter(processThreads_), handleCount};
    }

    static std::uint64_t toU64(const FILETIME& ft) { return (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime; }

    std::optional<std::string> exitedReason() const {
        if (!target_.processHandle) return std::nullopt;
        DWORD code = 0;
        if (GetExitCodeProcess(target_.processHandle, &code) && code != STILL_ACTIVE) return std::string("the process has exited");
        return std::nullopt;
    }

    void setupDisk(int diskNumber) {
        const std::wstring prefix = std::to_wstring(diskNumber);
        const Expansion e = expandEnglish(L"PhysicalDisk", L"*", L"Disk Read Bytes/sec");
        if (e.status != MetricStatus::Ok) {
            pdhFailure_ = e.reason;
            return;
        }
        std::wstring instance;
        for (const auto& p : e.paths) {
            const std::string name = instanceOfPath(p);
            const std::wstring w = toWide(name);
            if (w == prefix || w.starts_with(prefix + L" ")) {
                instance = w;
                break;
            }
        }
        if (instance.empty()) {
            pdhFailure_ = "Windows lists no PhysicalDisk instance for disk " + std::to_string(diskNumber);
            return;
        }
        static constexpr const wchar_t* kCounters[4] = {L"Disk Read Bytes/sec", L"Disk Reads/sec", L"Avg. Disk sec/Read", L"Current Disk Queue Length"};
        bool allOk = true;
        for (int i = 0; i < 4; ++i) {
            std::string failure;
            if (!pdh_->addEnglish(std::wstring(L"\\PhysicalDisk(") + instance + L")\\" + kCounters[i], disk_[i], failure)) {
                pdhFailure_ = failure;
                allOk = false;
                break;
            }
        }
        diskReady_ = allOk;
    }

    DiskPdhReading readDisk(bool collectedOk) {
        const auto missing = [&](MetricStatus st, const std::string& why) { return Measured<double>::missing(st, why); };
        DiskPdhReading r;
        if (!diskReady_ || !collectedOk) {
            const std::string why = !pdhFailure_.empty() ? pdhFailure_ : "the physical disk counters are not available";
            const MetricStatus st = info_.diskNumber.hasValue() ? MetricStatus::Invalid : MetricStatus::Ambiguous;
            r.readBytesPerSecond = r.readsPerSecond = r.avgReadSeconds = r.queueLength = missing(st, why);
            return r;
        }
        r.readBytesPerSecond = readCounter(disk_[0]);
        r.readsPerSecond = readCounter(disk_[1]);
        r.avgReadSeconds = readCounter(disk_[2]);
        r.queueLength = readCounter(disk_[3]);
        return r;
    }

    std::shared_ptr<inventory::INvmlProvider> nvml_;
    std::function<Result<std::vector<GpuInfo>>()> listAdapters_;
    SensorTarget target_;
    SensorTargetInfo info_;
    unsigned logical_ = 0;
    std::optional<unsigned> nvmlIndex_;
    MetricStatus nvmlStatus_ = MetricStatus::NotCollected;
    std::string nvmlReason_;
    std::string selectedLuid_;

    std::unique_ptr<PdhSession> pdh_;
    CounterGroup engine_, procDedicated_, procShared_, adapterDedicated_, adapterShared_;
    CounterGroup coreBusy_, corePerformance_, energy_;
    std::unique_ptr<PdhSession> processQuery_;
    TrackedCounter processVirtual_, processThreads_;
    std::optional<std::chrono::steady_clock::time_point> processCountersAt_;
    std::string processCountersFailure_;
    std::map<DWORD, TrackedThread> threads_;
    std::set<DWORD> deniedThreads_;
    std::optional<std::chrono::steady_clock::time_point> threadsListed_;
    std::optional<std::uint64_t> lastProcessCpu_;
    int threadsInProcess_ = 0;
    bool threadsUnexplained_ = false;
    bool listedUnreported_ = false;
    TrackedCounter disk_[4];
    bool diskReady_ = false;
    std::string pdhFailure_;
    bool first_ = true;
    int expansions_ = 0;
};

}  // namespace

std::shared_ptr<ISensorSources> makeSystemSensorSources(std::shared_ptr<inventory::INvmlProvider> nvml,
                                                        std::function<Result<std::vector<GpuInfo>>()> listAdapters) {
    return std::make_shared<SystemSensorSources>(std::move(nvml), std::move(listAdapters));
}

std::shared_ptr<ISensorSources> makeSystemSensorSources(inventory::HardwareService& hardware) {
    inventory::HardwareService* hw = &hardware;
    return makeSystemSensorSources(hardware.nvml(), [hw] { return hw->listAdapters(); });
}

}  // namespace ludoris::capture
