#include "detailed_trace_provider.h"

#include "../../inspection/byte_source.h"
#include "../../inspection/gamecode/symbol_names.h"
#include "../capture_events.h"
#include "detail_collector.h"
#include "etw_decoder.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace ludoris::capture::etw {

namespace {

constexpr unsigned long kAccessDenied = 5;
constexpr unsigned long kPrivilegeNotHeld = 1314;
constexpr unsigned long kInstanceNotFound = 4201;       // ERROR_WMI_INSTANCE_NOT_FOUND
constexpr std::size_t kRowBatch = 2000;                  // rows handed to the sink per step

// Kernel flags of Tier K (MASTER_PLAN B3.9) and the extra flag of Tier P.
constexpr unsigned long kKernelFlags = EVENT_TRACE_FLAG_CSWITCH | EVENT_TRACE_FLAG_DISPATCHER | EVENT_TRACE_FLAG_THREAD |
                                       EVENT_TRACE_FLAG_PROCESS | EVENT_TRACE_FLAG_DISK_IO | EVENT_TRACE_FLAG_DISK_IO_INIT |
                                       EVENT_TRACE_FLAG_FILE_IO | EVENT_TRACE_FLAG_FILE_IO_INIT |
                                       EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS;
constexpr unsigned long kProfileFlag = EVENT_TRACE_FLAG_PROFILE;
// Library loads and address-space changes. A Windows that refuses them still gets the flags above.
constexpr unsigned long kDetailKernelFlags = EVENT_TRACE_FLAG_IMAGE_LOAD | EVENT_TRACE_FLAG_VIRTUAL_ALLOC;

// Keyword masks chosen after TDH probing (docs\validation\B3-detailed.md).
constexpr std::uint64_t kFileKeywords = 0x80 | 0x100 | 0x200;             // KERNEL_FILE_KEYWORD_CREATE | _READ | _WRITE (12, 15, 16)
constexpr std::uint64_t kDiskKeywords = 0x8000000000000000ull;           // Kernel-Disk has only the Analytic keyword
constexpr std::uint64_t kProcessKeywords = 0x10 | 0x20 | 0x40;            // PROCESS | THREAD | IMAGE (events 1-6, 15)
constexpr std::uint64_t kMemoryKeywords = 0x80;                           // KERNEL_MEM_KEYWORD_WS_SWAP

// Our own session GUIDs (one per tier), fixed so a session is recognizably ours.
constexpr GUID kDetailSessionGuid = {0x6C0DE7A1, 0x5B13, 0x4A55, {0x9E, 0x21, 0x4C, 0x75, 0x64, 0x72, 0x69, 0x73}};
constexpr GUID kKernelSessionGuid = {0x6C0DE7A2, 0x5B13, 0x4A55, {0x9E, 0x21, 0x4C, 0x75, 0x64, 0x72, 0x69, 0x73}};

struct StageRecord {
    std::string stage;
    std::string target;
    unsigned long win32 = 0;
    std::string text;
    std::string note;
};

struct TierRecord {
    std::string name;
    bool attempted = false;
    bool started = false;
    std::string notAttempted;
    std::vector<StageRecord> stages;

    void add(std::string stage, std::string target, const EtwCall& call, std::string note = {}) {
        stages.push_back(StageRecord{std::move(stage), std::move(target), call.win32, call.text, std::move(note)});
    }
    const StageRecord* firstFailure() const {
        for (const auto& s : stages)
            if (s.win32 != 0) return &s;
        return nullptr;
    }
    std::string failureText() const {
        if (!attempted) return "not attempted: " + notAttempted;
        if (const auto* f = firstFailure())
            return f->stage + " " + f->target + " returned " + std::to_string(f->win32) + " (" + f->text + ")";
        return started ? std::string() : std::string("did not start");
    }
    unsigned long failureCode() const {
        const auto* f = firstFailure();
        return f ? f->win32 : 0;
    }
    nlohmann::json toJson() const {
        nlohmann::json j = {{"attempted", attempted}, {"started", started}};
        if (!attempted) j["reason"] = notAttempted;
        nlohmann::json list = nlohmann::json::array();
        for (const auto& s : stages) {
            nlohmann::json e = {{"stage", s.stage}, {"target", s.target}, {"win32", s.win32}, {"text", s.text}};
            if (!s.note.empty()) e["note"] = s.note;
            list.push_back(std::move(e));
        }
        j["stages"] = std::move(list);
        return j;
    }
};

bool isDenied(unsigned long code) { return code == kAccessDenied || code == kPrivilegeNotHeld; }

EtwCall stopOutcome(const EtwCall& stop) { return stop.win32 == kInstanceNotFound ? EtwCall{} : stop; }

// Which logical processors share a level-3 cache. Empty when Windows does not say: every processor is then one group.
std::vector<int> levelThreeGroups() {
    DWORD bytes = 0;
    GetLogicalProcessorInformationEx(RelationCache, nullptr, &bytes);
    std::vector<std::uint8_t> buffer(bytes);
    if (bytes == 0 || !GetLogicalProcessorInformationEx(RelationCache, reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data()), &bytes))
        return {};
    std::vector<int> groups;
    int next = 0;
    for (DWORD at = 0; at < bytes;) {
        const auto* info = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + at);
        if (info->Size == 0) break;
        at += info->Size;
        if (info->Relationship != RelationCache || info->Cache.Level != 3) continue;
        const std::size_t base = std::size_t{info->Cache.GroupMask.Group} * 64;
        for (std::size_t bit = 0; bit < 64; ++bit) {
            if ((info->Cache.GroupMask.Mask & (KAFFINITY{1} << bit)) == 0) continue;
            if (groups.size() <= base + bit) groups.resize(base + bit + 1, 0);
            groups[base + bit] = next;
        }
        ++next;
    }
    return groups;
}

// The function table of the game's own program file, read from disk; the running game is not looked at.
std::vector<inspection::PeFunctionRange> functionRangesOf(const std::filesystem::path& program) {
    if (program.empty()) return {};
    auto file = inspection::BoundedFileReader::open(program);
    if (!file) return {};
    const auto pe = inspection::parsePe(*file.value());
    if (!pe) return {};
    auto ranges = inspection::readFunctionRanges(*file.value(), pe.value());
    if (!ranges) return {};
    return std::move(ranges.value());
}

}  // namespace

TierPlan planTiers(const TokenFacts& token, bool attemptKernelTiersRegardlessOfToken) {
    TierPlan plan;
    plan.tierU = true;
    plan.tierK = token.elevated || attemptKernelTiersRegardlessOfToken;
    plan.tierP = plan.tierK && (token.systemProfilePrivilegePresent || attemptKernelTiersRegardlessOfToken);
    if (!plan.tierK) plan.kNote = "the process token is not elevated (kernel flags need Administrator); Ludoris never elevates";
    if (!plan.tierP)
        plan.pNote = !plan.tierK ? "needs Tier K (an elevated token) and SeSystemProfilePrivilege; Ludoris never elevates"
                                 : "the token does not hold SeSystemProfilePrivilege";
    return plan;
}

MetricStatus metricStatusForWin32(unsigned long win32) {
    switch (win32) {
    case 5:      // ERROR_ACCESS_DENIED
    case 1314:   // ERROR_PRIVILEGE_NOT_HELD
    case 1300:   // ERROR_NOT_ALL_ASSIGNED
        return MetricStatus::Denied;
    case 1:      // ERROR_INVALID_FUNCTION
    case 50:     // ERROR_NOT_SUPPORTED
    case 120:    // ERROR_CALL_NOT_IMPLEMENTED
    case 1168:   // ERROR_NOT_FOUND (provider not registered)
    case 1058:   // ERROR_SERVICE_DISABLED
        return MetricStatus::Unsupported;
    default:
        return MetricStatus::NotCollected;
    }
}

std::string detailSessionName(const SessionId& id) { return "Ludoris-Detail-" + id.toString(); }
std::string kernelSessionName(const SessionId& id) { return "Ludoris-Kernel-" + id.toString(); }

struct DetailedTraceProvider::Impl {
    struct Sess {
        std::string name;
        TRACEHANDLE handle = 0;
        bool started = false;
        TRACEHANDLE traceHandle = 0;
        bool opened = false;
        std::thread thread;
        std::atomic<bool> done{false};
        unsigned long processTraceResult = 0;
        std::unique_ptr<EtwDecoder> decoder;
        EtwOrigin origin = EtwOrigin::Manifest;
        std::atomic<std::uint64_t> records{0};
        EtwSessionStats stats;
        EtwCall statsCall;
        bool statsQueried = false;
        EtwCall stopCall;
        bool stopAttempted = false;
        EtwCall closeCall;
    };
    struct Enabled {
        bool file = false, disk = false, process = false, memory = false;
    };

    explicit Impl(DetailedTraceOptions o) : opt(std::move(o)) {
        api = opt.api ? opt.api : std::shared_ptr<IEtwApi>(makeRealEtwApi());
    }
    ~Impl() { stopAll(); }

    Status start(const ProviderContext& context);
    void startUserTier();
    void startKernelTier();
    bool openTraces();
    void abortStart();
    Error startError() const;
    void emitUnavailableSamples();
    void spawnThreads();

    void onRecord(Sess& s, const EVENT_RECORD& record);
    void flusherLoop();
    void sendRows(std::vector<EtwRow>&& rows);
    void emitEvent(const std::string& kind, nlohmann::json detail);
    std::int64_t nowNs() const;

    ProviderStopReport stopAll();
    void teardown(const std::string& why);
    void joinConsumer(Sess& s, nlohmann::json& log);

    nlohmann::json tiersJson() const { return {{"U", tierU.toJson()}, {"K", tierK.toJson()}, {"P", tierP.toJson()}}; }

    DetailedTraceOptions opt;
    std::shared_ptr<IEtwApi> api;
    ProviderContext ctx;
    TokenFacts token;
    TierPlan plan;
    TierRecord tierU{"U"}, tierK{"K"}, tierP{"P"};
    Enabled enabled;
    Sess u, k;
    std::string pidFilterNote;

    std::mutex lifecycle;           // start/teardown
    bool began = false;
    bool tornDown = false;
    std::atomic<bool> stopping{false};
    std::atomic<bool> failureReported{false};
    nlohmann::json teardownLog = nlohmann::json::object();

    std::mutex aggMutex;
    std::unique_ptr<EtwAggregator> agg;
    std::unique_ptr<DetailCollector> collector;  // guarded by aggMutex, like agg
    bool kernelDetail = false;                   // the image and address-space flags were accepted
    EtwFamilies families;
    EtwOrigin ioOrigin = EtwOrigin::Manifest;
    std::int64_t startNs = 0;

    std::mutex sendMutex;
    std::uint64_t rowsSent = 0;
    std::uint64_t rowsBudgetDropped = 0;
    bool budgetEventSent = false;
    EtwAggregatorStats finalAggStats;
    std::uint64_t totalCpuSamples = 0;

    std::thread flusher;
    bool flusherStarted = false;
    std::mutex flusherMutex;
    std::condition_variable flusherCv;
    std::atomic<bool> flusherStop{false};
    nlohmann::json decoderDetail = nlohmann::json::object();
};

// ---------------------------------------------------------------------------------------------------------------------

std::int64_t DetailedTraceProvider::Impl::nowNs() const {
    if (!ctx.clock) return 0;
    const auto now = ctx.clock->nowElapsed();
    return now ? now.value().value : 0;
}

void DetailedTraceProvider::Impl::emitEvent(const std::string& kind, nlohmann::json detail) {
    if (!ctx.sink) return;
    ctx.sink->onEvent(CaptureEvent{kind, ElapsedNs{nowNs()}, std::move(detail)});
}

void DetailedTraceProvider::Impl::startUserTier() {
    tierU.attempted = true;
    u.name = detailSessionName(ctx.session);
    u.origin = EtwOrigin::Manifest;
    EtwSessionSpec spec;
    spec.name = u.name;
    spec.sessionGuid = kDetailSessionGuid;
    spec.bufferKb = 64;
    spec.maxBuffers = 128;
    const EtwCall started = api->startSession(spec, u.handle);
    tierU.add("StartTraceW", u.name, started);
    if (!started.ok()) return;                      // denied or failed: recorded, never retried
    u.started = true;

    struct ProviderSpec {
        const GUID* guid;
        const char* label;
        std::uint64_t keywords;
        bool pidFilter;
        bool* flag;
    };
    const ProviderSpec providers[] = {
        {&kProviderKernelFile, "Microsoft-Windows-Kernel-File", kFileKeywords, true, &enabled.file},
        {&kProviderKernelDisk, "Microsoft-Windows-Kernel-Disk", kDiskKeywords, false, &enabled.disk},
        {&kProviderKernelProcess, "Microsoft-Windows-Kernel-Process", kProcessKeywords, false, &enabled.process},
        {&kProviderKernelMemory, "Microsoft-Windows-Kernel-Memory", kMemoryKeywords, false, &enabled.memory},
    };
    for (const auto& p : providers) {
        EtwProviderEnable enable;
        enable.provider = *p.guid;
        enable.label = p.label;
        enable.matchAnyKeyword = p.keywords;
        if (p.pidFilter) enable.pidFilter = {ctx.process.pid};
        EtwCall call = api->enableProvider(u.handle, enable);
        std::string note;
        if (p.pidFilter) {
            if (call.ok()) {
                pidFilterNote = "EVENT_FILTER_TYPE_PID accepted for Kernel-File";
                note = "pid filter applied";
            } else if (call.win32 == ERROR_INVALID_PARAMETER || call.win32 == ERROR_NOT_SUPPORTED || call.win32 == ERROR_INVALID_FUNCTION) {
                // The provider rejects the PID filter (not a rights problem): record it and enable without it. Events of
                // other processes are then dropped in the callback instead.
                tierU.add("EnableTraceEx2", enable.label + " (with PID filter)", call, "pid filter rejected; enabling without it");
                pidFilterNote = "EVENT_FILTER_TYPE_PID rejected by Kernel-File with " + std::to_string(call.win32);
                enable.pidFilter.clear();
                call = api->enableProvider(u.handle, enable);
                note = "no pid filter";
            }
        }
        tierU.add("EnableTraceEx2", enable.label, call, note);
        *p.flag = call.ok();
    }
    if (!(enabled.file || enabled.disk || enabled.process || enabled.memory)) {
        // A session without a single enabled provider is useless: stop our own session and report the tier as failed.
        const EtwCall stop = api->stopSession(u.name);
        tierU.add("ControlTraceW(STOP)", u.name, stopOutcome(stop), "no provider could be enabled");
        u.started = false;
    }
}

void DetailedTraceProvider::Impl::startKernelTier() {
    tierK.attempted = true;
    k.name = kernelSessionName(ctx.session);
    k.origin = EtwOrigin::Kernel;
    EtwSessionSpec spec;
    spec.name = k.name;
    spec.systemLogger = true;
    spec.sessionGuid = kKernelSessionGuid;
    spec.bufferKb = 128;
    spec.maxBuffers = 128;
    const EtwCall started = api->startSession(spec, k.handle);
    tierK.add("StartTraceW", k.name + " (EVENT_TRACE_SYSTEM_LOGGER_MODE)", started);
    if (!started.ok()) return;
    k.started = true;
    std::array<unsigned long, 8> masks{};
    unsigned long base = kKernelFlags | kDetailKernelFlags;
    masks[0] = base;
    EtwCall flags = api->setSystemFlags(k.handle, masks);
    kernelDetail = flags.ok();
    if (!flags.ok() && !isDenied(flags.win32)) {
        // Refused as a whole, not for lack of rights: once more without the newer flags.
        tierK.stages.push_back(StageRecord{"TraceSetInformation(TraceSystemTraceEnableFlagsInfo)", k.name, 0, {},
                                           "IMAGE_LOAD|VIRTUAL_ALLOC refused with " + std::to_string(flags.win32) + "; continuing without them"});
        base = kKernelFlags;
        masks[0] = base;
        flags = api->setSystemFlags(k.handle, masks);
    }
    tierK.add("TraceSetInformation(TraceSystemTraceEnableFlagsInfo)", k.name, flags,
              std::string("CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS") +
                  (kernelDetail ? "|IMAGE_LOAD|VIRTUAL_ALLOC" : ""));
    if (!flags.ok()) {
        const EtwCall stop = api->stopSession(k.name);
        tierK.add("ControlTraceW(STOP)", k.name, stopOutcome(stop), "kernel flags could not be set");
        k.started = false;
        return;
    }
    tierK.started = true;

    // Tier P: add PROFILE sampling to the running kernel session. A failure here does not affect Tier K.
    tierP.attempted = plan.tierP;
    if (!plan.tierP) {
        tierP.notAttempted = plan.pNote;
        return;
    }
    const EtwCall privilege = api->enableSystemProfilePrivilege();
    tierP.add("AdjustTokenPrivileges(SeSystemProfilePrivilege)", "process token", privilege);
    if (!privilege.ok()) return;
    masks[0] = base | kProfileFlag;
    const EtwCall profile = api->setSystemFlags(k.handle, masks);
    tierP.add("TraceSetInformation(TraceSystemTraceEnableFlagsInfo)", k.name, profile, "adds PROFILE");
    tierP.started = profile.ok();
}

bool DetailedTraceProvider::Impl::openTraces() {
    // The consumer threads start after the aggregator exists; here only the trace handles are opened.
    for (Sess* s : {&u, &k}) {
        if (!s->started) continue;
        TierRecord& tier = (s == &u) ? tierU : tierK;
        s->decoder = std::make_unique<EtwDecoder>();
        const EtwCall call = api->openTrace(s->name, [this, s](const EVENT_RECORD& r) { onRecord(*s, r); }, s->traceHandle);
        tier.add("OpenTraceW", s->name, call);
        if (!call.ok()) {
            const EtwCall stop = api->stopSession(s->name);
            tier.add("ControlTraceW(STOP)", s->name, stopOutcome(stop), "trace could not be opened");
            s->started = false;
            tier.started = false;
            if (s == &k) tierP.started = false;
            continue;
        }
        s->opened = true;
        tier.started = true;
    }
    return u.started || k.started;
}

Error DetailedTraceProvider::Impl::startError() const {
    // Rights first: any access-denied class failure makes this rights_denied (the tiers are the evidence).
    bool denied = false, unsupported = false;
    for (const TierRecord* t : {&tierU, &tierK}) {
        if (!t->attempted) continue;
        const auto code = t->failureCode();
        if (isDenied(code)) denied = true;
        else if (metricStatusForWin32(code) == MetricStatus::Unsupported) unsupported = true;
    }
    const std::string detail = tiersJson().dump();
    if (denied)
        return makeError(ErrorCode::RightsDenied, Subsystem::Capture,
                         "The detailed trace needs rights this account does not have (Performance Log Users membership or an elevated terminal).",
                         detail, false,
                         "Join the Performance Log Users group and sign out and in again, or run the detailed trace from an elevated terminal you open yourself. Ludoris never elevates.");
    if (unsupported)
        return makeError(ErrorCode::Unsupported, Subsystem::Capture, "The detailed trace is not supported on this system.", detail);
    return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The detailed trace sessions could not be started.", detail);
}

void DetailedTraceProvider::Impl::abortStart() {
    for (Sess* s : {&u, &k}) {
        if (s->opened) {
            api->closeTrace(s->traceHandle);
            s->opened = false;
        }
        if (s->started) {
            const EtwCall stop = api->stopSession(s->name);
            if (stop.win32 != 0 && stop.win32 != kInstanceNotFound)
                (s == &u ? tierU : tierK).add("ControlTraceW(STOP)", s->name, stop, "start aborted");
            s->started = false;
        }
    }
}

void DetailedTraceProvider::Impl::emitUnavailableSamples() {
    const std::string entity = "pid:" + std::to_string(ctx.process.pid);
    auto sample = [&](const char* id, MetricScope scope, const char* unit, MetricStatus status, const std::string& reason) {
        SensorSample s;
        s.session = ctx.session;
        s.intervalStart = ElapsedNs{startNs};
        s.intervalEnd = ElapsedNs{startNs};
        s.source = "etw";
        s.scope = scope;
        s.metricId = id;
        s.entityId = entity;
        s.unit = unit;
        s.status = status;                         // never a value
        s.reason = reason;
        ctx.sink->onSensor(std::move(s));
    };
    const std::string uWhy = tierU.failureText();
    const std::string kWhy = tierK.failureText();
    const MetricStatus uStatus = tierU.attempted ? metricStatusForWin32(tierU.failureCode()) : MetricStatus::Denied;
    const MetricStatus kStatus = tierK.attempted ? metricStatusForWin32(tierK.failureCode()) : MetricStatus::Denied;
    const std::string needK = "needs elevated detailed trace (Tier K): ";
    // I/O families: fed by Tier K or by the matching Tier U provider.
    auto ioReason = [&](const char* provider, bool providerEnabled) {
        std::string why = std::string("needs Tier U (") + provider + ") or Tier K. Tier U: ";
        if (tierU.started && !providerEnabled) why += "started without this provider (see tiers.U.stages)";
        else why += uWhy.empty() ? "unavailable" : uWhy;
        why += ". Tier K: " + kWhy;
        return why;
    };
    const MetricStatus ioStatus = tierU.started ? MetricStatus::NotCollected : (tierU.attempted ? uStatus : kStatus);
    if (!families.file) {
        const std::string why = ioReason("Kernel-File", enabled.file);
        sample(metric::kProcessFileIoOps, MetricScope::Process, "count", ioStatus, why);
        sample(metric::kProcessFileReadBytes, MetricScope::Process, "bytes", ioStatus, why);
        sample(metric::kProcessFileWriteBytes, MetricScope::Process, "bytes", ioStatus, why);
    }
    if (!families.disk) {
        const std::string why = ioReason("Kernel-Disk", enabled.disk);
        sample(metric::kProcessDiskReadBytes, MetricScope::Process, "bytes", ioStatus, why);
        sample(metric::kProcessDiskWriteBytes, MetricScope::Process, "bytes", ioStatus, why);
        sample(metric::kProcessDiskReadLatencyMs, MetricScope::Process, "ms", ioStatus, why);
    }
    if (!families.scheduler) {
        const std::string why = needK + kWhy;
        sample(metric::kThreadCpuMs, MetricScope::Thread, "ms", kStatus, why);
        sample(metric::kThreadReadyMs, MetricScope::Thread, "ms", kStatus, why);
        sample(metric::kThreadWaitCount, MetricScope::Thread, "count", kStatus, why);
        sample(metric::kProcessCpuMs, MetricScope::Process, "ms", kStatus, why);
        sample(metric::kProcessReadyMs, MetricScope::Process, "ms", kStatus, why);
        sample(metric::kProcessWaitCount, MetricScope::Process, "count", kStatus, why);
    }
    if (!families.hardFaults) {
        const std::string why = needK + kWhy;
        sample(metric::kProcessHardFaults, MetricScope::Process, "count", kStatus, why);
        sample(metric::kProcessHardFaultBytes, MetricScope::Process, "bytes", kStatus, why);
    }
    if (!families.sampling) {
        const std::string why = tierP.attempted ? ("Tier P: " + tierP.failureText())
                                                : ("needs Tier P: " + (tierK.started ? tierP.notAttempted : "Tier K is not running; " + plan.pNote));
        sample(metric::kCpuSampling, MetricScope::Process, "samples", MetricStatus::Unsupported, why);
        sample(metric::kProcessCpuSamples, MetricScope::Process, "samples", MetricStatus::Unsupported, why);
    }
    if (!families.wsSwap) {
        sample(metric::kProcessWsOutPages, MetricScope::Process, "pages", tierU.started ? MetricStatus::NotCollected : uStatus,
               tierU.started ? std::string("Kernel-Memory could not be enabled (see tiers.U.stages)") : "needs Tier U (Kernel-Memory). Tier U: " + uWhy);
    }
}

void DetailedTraceProvider::Impl::spawnThreads() {
    for (Sess* s : {&u, &k}) {
        if (!s->opened) continue;
        s->thread = std::thread([this, s] {
            s->processTraceResult = api->processTrace(s->traceHandle);
            s->done.store(true);
            if (!stopping.load() && !failureReported.exchange(true) && ctx.onFailure) {
                ctx.onFailure(StopReason::ProviderFailure,
                              makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The detailed trace consumer ended unexpectedly.",
                                        "ProcessTrace(" + s->name + ") returned " + std::to_string(s->processTraceResult)));
            }
        });
    }
    flusher = std::thread([this] { flusherLoop(); });
    flusherStarted = true;
}

Status DetailedTraceProvider::Impl::start(const ProviderContext& context) {
    std::lock_guard lock(lifecycle);
    if (began) return makeError(ErrorCode::InvalidState, Subsystem::Capture, "The detailed trace was already started.");
    if (!opt.disclosureAccepted)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture,
                         "The detailed trace needs the system-trace disclosure to be accepted first.", "disclosureAccepted is false", false,
                         "Pass --accept-system-trace after reading that ETW is system-wide, events are filtered in memory to the game and nothing unrelated is stored.");
    if (!context.sink || !context.clock || context.process.pid == 0)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "The detailed trace needs a sink, a session clock and a target process.");
    began = true;
    ctx = context;

    if (opt.token) {
        token = *opt.token;
    } else if (auto facts = queryTokenFacts()) {
        token = facts.value();
    }
    plan = planTiers(token, opt.attemptKernelTiersRegardlessOfToken);
    startNs = nowNs();

    startUserTier();
    if (plan.tierK) startKernelTier();
    else tierK.notAttempted = plan.kNote;
    if (!plan.tierK) tierP.notAttempted = plan.pNote;
    else if (!tierK.started) tierP.notAttempted = "Tier K did not start (" + tierK.failureText() + ")";

    if (!openTraces()) {
        abortStart();
        return startError();
    }

    // What the running tiers can feed.
    const bool kRunning = k.started && tierK.started;
    const bool uRunning = u.started && tierU.started;
    families.scheduler = kRunning;
    families.hardFaults = kRunning;
    families.sampling = kRunning && tierP.started;
    families.file = kRunning || (uRunning && enabled.file);
    families.disk = kRunning || (uRunning && enabled.disk);
    families.wsSwap = uRunning && enabled.memory;
    ioOrigin = kRunning ? EtwOrigin::Kernel : EtwOrigin::Manifest;

    EtwAggregatorConfig config;
    config.targetPid = ctx.process.pid;
    config.originNs = startNs;
    config.binNs = opt.binNs;
    config.maxThreadRows = opt.maxThreadRows;
    config.ioOrigin = ioOrigin;
    config.responseTimeTickNs = opt.responseTimeTickNs;
    config.families = families;
    {
        std::lock_guard aggLock(aggMutex);
        agg = std::make_unique<EtwAggregator>(config);
        // Threads that already exist: a snapshot of the target's own threads taken after the providers are enabled.
        const auto threads = api->listThreads(ctx.process.pid);
        agg->seedThreads(threads);

        DetailConfig d;
        d.targetPid = ctx.process.pid;
        d.originNs = startNs;
        d.binNs = opt.binNs;
        d.gameExecutable = ctx.gameExecutable.wstring();
        d.cpuGroups = opt.cpuGroups.empty() ? levelThreeGroups() : opt.cpuGroups;
        const bool kernelImages = kRunning && kernelDetail;
        d.images = kernelImages || (uRunning && enabled.process);
        d.imageOrigin = kernelImages ? EtwOrigin::Kernel : EtwOrigin::Manifest;
        if (!d.images) d.imagesNote = "needs Tier U (Kernel-Process) or Tier K";
        d.files = families.file;
        d.fileOrigin = ioOrigin;
        d.allocations = kRunning && kernelDetail;
        d.scheduler = families.scheduler;
        d.sampling = families.sampling;
        collector = std::make_unique<DetailCollector>(std::move(d));
        collector->seedThreads(threads);
    }

    emitUnavailableSamples();
    emitEvent("detailed_trace_tiers", {{"tiers", tiersJson()},
                                       {"io_source", ioOrigin == EtwOrigin::Kernel ? "kernel" : "manifest"},
                                       {"pid_filter", pidFilterNote}});
    spawnThreads();
    return Ok();
}

void DetailedTraceProvider::Impl::onRecord(Sess& s, const EVENT_RECORD& record) {
    s.records.fetch_add(1, std::memory_order_relaxed);
    EtwEvent event;
    if (!s.decoder->decode(record, *ctx.clock, s.origin, event)) return;
    std::lock_guard lock(aggMutex);
    if (agg) agg->ingest(event);
    if (collector) collector->ingest(event);
}

void DetailedTraceProvider::Impl::sendRows(std::vector<EtwRow>&& rows) {
    std::lock_guard lock(sendMutex);
    std::size_t sent = 0;
    for (auto& row : rows) {
        if (rowsSent >= opt.maxTotalRows) {
            ++rowsBudgetDropped;
            continue;
        }
        SensorSample s;
        s.session = ctx.session;
        s.intervalStart = ElapsedNs{row.startNs};
        s.intervalEnd = ElapsedNs{row.endNs};
        s.source = "etw";
        s.scope = row.scope == EtwRowScope::Thread ? MetricScope::Thread : MetricScope::Process;
        s.metricId = std::move(row.metricId);
        s.entityId = std::move(row.entityId);
        s.unit = std::move(row.unit);
        s.value = row.value;
        s.status = MetricStatus::Ok;
        ctx.sink->onSensor(std::move(s));
        ++rowsSent;
        if (++sent % kRowBatch == 0) std::this_thread::yield();    // bounded batches: never a tight flood
    }
    if (rowsBudgetDropped > 0 && !budgetEventSent) {
        budgetEventSent = true;
        emitEvent("etw_row_budget_exhausted", {{"max_total_rows", opt.maxTotalRows}});
    }
}

void DetailedTraceProvider::Impl::flusherLoop() {
    const auto limitNs = std::chrono::duration_cast<std::chrono::nanoseconds>(opt.maxDuration).count();
    const auto allowanceNs = std::chrono::duration_cast<std::chrono::nanoseconds>(opt.deliveryAllowance).count();
    for (;;) {
        {
            std::unique_lock lock(flusherMutex);
            flusherCv.wait_for(lock, opt.flushInterval, [this] { return flusherStop.load(); });
        }
        if (flusherStop.load()) return;
        const std::int64_t now = nowNs();
        std::vector<EtwRow> rows;
        {
            std::lock_guard lock(aggMutex);
            if (agg) {
                agg->advanceWatermark(now - allowanceNs);
                rows = agg->drain();
            }
            if (collector) {
                auto more = collector->drain(now - allowanceNs);
                rows.insert(rows.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
            }
        }
        sendRows(std::move(rows));
        if (now - startNs >= limitNs) {
            emitEvent("detailed_trace_duration_limit", {{"max_duration_ms", opt.maxDuration.count()}});
            teardown("duration_limit");
            return;
        }
    }
}

void DetailedTraceProvider::Impl::joinConsumer(Sess& s, nlohmann::json& log) {
    if (!s.thread.joinable()) return;
    const auto deadline = std::chrono::steady_clock::now() + opt.consumerJoinTimeout;
    while (!s.done.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!s.done.load()) {
        // The session is stopped but ProcessTrace has not returned: close the trace handle to release it.
        s.closeCall = api->closeTrace(s.traceHandle);
        s.opened = false;
        log[s.name]["forced_close_trace_win32"] = s.closeCall.win32;
        const auto second = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!s.done.load() && std::chrono::steady_clock::now() < second) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    s.thread.join();
}

void DetailedTraceProvider::Impl::teardown(const std::string& why) {
    std::lock_guard lock(lifecycle);
    if (tornDown) return;
    tornDown = true;
    if (!began) return;
    stopping.store(true);
    teardownLog["reason"] = why;

    // 1. lost-event and buffer counts, read before the session goes away
    for (Sess* s : {&u, &k}) {
        if (!s->started) continue;
        s->statsCall = api->querySession(s->name, s->stats);
        s->statsQueried = s->statsCall.ok();
    }
    // 2. stop our own sessions by our own names
    for (Sess* s : {&u, &k}) {
        if (!s->started) continue;
        s->stopAttempted = true;
        s->stopCall = api->stopSession(s->name);
        s->started = false;
    }
    // 3. join the consumers (ProcessTrace returns once the session is stopped and drained)
    nlohmann::json joinLog = nlohmann::json::object();
    for (Sess* s : {&u, &k}) joinConsumer(*s, joinLog);
    // 4. close the trace handles
    for (Sess* s : {&u, &k}) {
        if (s->opened) {
            s->closeCall = api->closeTrace(s->traceHandle);
            s->opened = false;
        }
    }
    teardownLog["join"] = joinLog;

    // 5. the flusher (unless it is the caller), then the final rows
    flusherStop.store(true);
    flusherCv.notify_all();
    if (flusher.joinable() && flusher.get_id() != std::this_thread::get_id()) flusher.join();

    std::vector<EtwRow> rows;
    DetailFacts learned;
    const std::int64_t endNs = std::max(nowNs(), startNs);
    {
        std::lock_guard aggLock(aggMutex);
        if (agg) {
            rows = agg->finish(endNs);
            finalAggStats = agg->stats();
            totalCpuSamples = agg->totalCpuSamples();
        }
        if (collector) {
            auto more = collector->finish(endNs);
            rows.insert(rows.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
            const auto codeFile = [this] {
                return collector->codeModuleName() == "gameassembly.dll" ? ctx.gameExecutable.parent_path() / L"GameAssembly.dll"
                                                                        : ctx.gameExecutable;
            };
            learned = collector->facts(endNs, [&codeFile] { return functionRangesOf(codeFile()); });
            // Which build of that file the offsets belong to, so that names are only given to the same one.
            for (auto& [kind, value] : learned)
                if (kind == "cpu_samples") value["code_file"] = inspection::gamecode::codeFileKey(codeFile());
        }
    }
    sendRows(std::move(rows));
    if (ctx.sink)
        for (auto& [kind, value] : learned) ctx.sink->onEvent(factEvent(kind, ElapsedNs{endNs}, std::move(value)));

    // 6. verify that none of our sessions survived (a leftover is a bug: it is reported and stopped by our own name)
    nlohmann::json leftover = nlohmann::json::array();
    for (const char* prefix : {"Ludoris-Detail-", "Ludoris-Kernel-"}) {
        auto listed = api->listSessions(prefix);
        if (!listed) continue;
        for (const auto& name : listed.value()) {
            if (name == u.name || name == k.name) {
                leftover.push_back(name);
                api->stopSession(name);
            }
        }
    }
    teardownLog["leftover_sessions"] = leftover;
    if (!leftover.empty()) emitEvent("etw_session_leftover", {{"sessions", leftover}});

    // 7. decoder diagnostics (read after the consumers are joined)
    for (Sess* s : {&u, &k}) {
        if (!s->decoder) continue;
        const auto& d = s->decoder->stats();
        decoderDetail[s->name] = {{"decoded", d.decoded}, {"ignored", d.ignored}, {"schemaErrors", d.schemaErrors},
                                  {"truncated", d.truncated}, {"cachedSchemas", s->decoder->cachedSchemas()},
                                  {"schemaProblems", d.schemaProblems}};
        if (d.schemaErrors > 0) emitEvent("etw_schema_mismatch", {{"session", s->name}, {"problems", d.schemaProblems}});
    }
    const std::uint64_t lost = u.stats.eventsLost + k.stats.eventsLost;
    const std::uint64_t buffers = u.stats.buffersLost + k.stats.buffersLost;
    const std::uint64_t rtBuffers = u.stats.realTimeBuffersLost + k.stats.realTimeBuffersLost;
    if (lost > 0 || buffers > 0 || rtBuffers > 0)
        emitEvent("etw_events_lost", {{"lostEvents", lost}, {"buffersLost", buffers}, {"realTimeBuffersLost", rtBuffers}});
}

ProviderStopReport DetailedTraceProvider::Impl::stopAll() {
    stopping.store(true);
    flusherStop.store(true);
    flusherCv.notify_all();
    if (flusher.joinable() && flusher.get_id() != std::this_thread::get_id()) flusher.join();
    teardown("stop");

    ProviderStopReport report;
    nlohmann::json sessions = nlohmann::json::object();
    std::uint64_t lost = 0, buffersLost = 0, rtLost = 0, processed = 0;
    for (const Sess* s : {&u, &k}) {
        if (s->name.empty()) continue;
        nlohmann::json j = {{"records", s->records.load()}, {"statsQueried", s->statsQueried},
                            {"stopWin32", s->stopCall.win32}, {"processTraceResult", s->processTraceResult}};
        if (s->statsQueried) {
            j["lostEvents"] = s->stats.eventsLost;
            j["buffersLost"] = s->stats.buffersLost;
            j["realTimeBuffersLost"] = s->stats.realTimeBuffersLost;
            j["buffersWritten"] = s->stats.buffersWritten;
            lost += s->stats.eventsLost;
            buffersLost += s->stats.buffersLost;
            rtLost += s->stats.realTimeBuffersLost;
        } else if (s->stopAttempted) {
            j["queryWin32"] = s->statsCall.win32;
            j["queryText"] = s->statsCall.text;
        }
        processed += s->records.load();
        sessions[s->name] = std::move(j);
        // A name is "released" once ControlTraceW(STOP) succeeded or the session was already gone.
        if (s->stopAttempted && (s->stopCall.win32 == 0 || s->stopCall.win32 == kInstanceNotFound))
            report.released.push_back("etw-session:" + s->name);
        if (s->decoder) report.released.push_back("etw-consumer-thread:" + s->name);
    }
    if (flusherStarted) report.released.push_back("etw-flusher-thread");
    auto ioJson = [](const EtwIoTotals& t) {
        return nlohmann::json{{"fileOps", t.fileOps}, {"fileBytes", t.fileBytes}, {"diskReadBytes", t.diskReadBytes},
                              {"diskWriteBytes", t.diskWriteBytes}};
    };
    const auto& a = finalAggStats;
    report.detail = {{"lostEvents", lost},
                     {"buffersLost", buffersLost},
                     {"realTimeBuffersLost", rtLost},
                     {"eventsProcessed", processed},
                     {"sessions", sessions},
                     {"aggregator",
                      {{"eventsSeen", a.eventsSeen}, {"eventsAccepted", a.eventsAccepted},
                       {"eventsDroppedNotTarget", a.eventsDroppedNotTarget}, {"eventsLate", a.eventsLate},
                       {"outOfOrderClamped", a.outOfOrderClamped}, {"cpuStateMismatches", a.cpuStateMismatches},
                       {"threadCapDrops", a.threadCapDrops}, {"binForcedFinalizations", a.binForcedFinalizations},
                       {"rowsDropped", a.rowsDropped}, {"rowsProduced", a.rowsProduced}, {"cpuSamples", totalCpuSamples},
                       {"ioFromManifest", ioJson(a.ioFromManifest)}, {"ioFromKernel", ioJson(a.ioFromKernel)}}},
                     {"rowsSent", rowsSent},
                     {"rowsDroppedByBudget", rowsBudgetDropped},
                     {"decoders", decoderDetail},
                     {"cleanup", teardownLog},
                     {"tiers", tiersJson()}};
    return report;
}

// ---------------------------------------------------------------------------------------------------------------------

DetailedTraceProvider::DetailedTraceProvider(DetailedTraceOptions options) : impl_(std::make_unique<Impl>(std::move(options))) {}
DetailedTraceProvider::~DetailedTraceProvider() = default;

Status DetailedTraceProvider::start(const ProviderContext& ctx) { return impl_->start(ctx); }
ProviderStopReport DetailedTraceProvider::stop() { return impl_->stopAll(); }
nlohmann::json DetailedTraceProvider::tiers() const { return impl_->tiersJson(); }

nlohmann::json DetailedTraceProvider::versions() const {
    nlohmann::json events = nlohmann::json::array();
    for (const auto& s : etwEventSpecs())
        events.push_back({{"event", s.label}, {"classic", s.classic}, {"selector", s.selector},
                          {"origin", s.origin == EtwOrigin::Manifest ? "manifest" : "kernel"}});
    return {{"provider", "detailed_etw"},
            {"bin_ms", impl_->opt.binNs / 1'000'000},
            {"max_duration_s", std::chrono::duration_cast<std::chrono::seconds>(impl_->opt.maxDuration).count()},
            {"thread_row_cap", impl_->opt.maxThreadRows},
            {"max_total_rows", impl_->opt.maxTotalRows},
            {"disk_response_time_tick_ns", impl_->opt.responseTimeTickNs},
            {"tiers", impl_->tiersJson()},
            {"decoded_events", events}};
}

}  // namespace ludoris::capture::etw
