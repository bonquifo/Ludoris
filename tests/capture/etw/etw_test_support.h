#pragma once
// Test-only helpers for the detailed-ETW tests (B3.9): hand-built SYNTHETIC EVENT_RECORDs that follow the TDH-reported
// layouts (nothing here is a measurement), a recording sink, and a scripted IEtwApi that stands in for ETW so partial
// failure, stop order and session cleanup can be tested without ETW rights.
#include "../../../src/capture/capture_events.h"
#include "../../../src/capture/etw/etw_aggregator.h"
#include "../../../src/capture/etw/etw_api.h"
#include "../../../src/capture/etw/etw_decoder.h"
#include "../../../src/capture/session_clock.h"

#include <windows.h>
#include <evntcons.h>
#include <evntrace.h>

#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace ludoris::capture::etw::testing {

// 10 MHz QPC (1 tick = 100 ns), origin 0: elapsed ns = ticks * 100.
inline SessionClock testClock() {
    ClockMetadata m;
    m.qpcFrequency = 10'000'000;
    m.originQpcTicks = 0;
    return SessionClock::fromMetadata(m);
}
// Tick scale of the synthetic records: replay tests use origin 0 and 10 MHz; tests against a live SessionClock set both.
struct TickScale {
    std::int64_t base = 0;
    std::int64_t freq = 10'000'000;
};
inline TickScale& tickScale() {
    static TickScale scale;
    return scale;
}
inline std::int64_t msToTicks(double ms) {
    return tickScale().base + static_cast<std::int64_t>(ms * static_cast<double>(tickScale().freq) / 1000.0);
}
inline std::int64_t msToNs(double ms) { return static_cast<std::int64_t>(ms * 1'000'000.0); }

class EtwSink final : public ICaptureSink {
public:
    void onFrame(FrameSample&&) override {}
    void onSensor(SensorSample&& s) override {
        std::lock_guard<std::mutex> lock(mutex_);
        samples_.push_back(std::move(s));
    }
    void onEvent(CaptureEvent&& e) override {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(std::move(e));
    }
    std::vector<SensorSample> samples() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return samples_;
    }
    std::vector<CaptureEvent> events() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return events_;
    }
    std::size_t eventCount(const std::string& kind) const {
        std::size_t n = 0;
        for (const auto& e : events())
            if (e.kind == kind) ++n;
        return n;
    }
    std::vector<SensorSample> byMetric(const std::string& id) const {
        std::vector<SensorSample> out;
        for (auto& s : samples())
            if (s.metricId == id) out.push_back(s);
        return out;
    }
    std::vector<SensorSample> nonOk() const {
        std::vector<SensorSample> out;
        for (auto& s : samples())
            if (s.status != MetricStatus::Ok) out.push_back(s);
        return out;
    }

private:
    mutable std::mutex mutex_;
    std::vector<SensorSample> samples_;
    std::vector<CaptureEvent> events_;
};

// Little-endian payload builder.
class Payload {
public:
    Payload& u8(std::uint8_t v) { return raw(&v, 1); }
    Payload& u16(std::uint16_t v) { return raw(&v, 2); }
    Payload& u32(std::uint32_t v) { return raw(&v, 4); }
    Payload& u64(std::uint64_t v) { return raw(&v, 8); }
    Payload& ptr(std::uint64_t v) { return u64(v); }       // 64-bit records
    Payload& wstr(const std::wstring& v) { return raw(v.c_str(), (v.size() + 1) * sizeof(wchar_t)); }   // NUL-terminated
    const std::vector<std::uint8_t>& bytes() const { return bytes_; }

private:
    Payload& raw(const void* p, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(p);
        bytes_.insert(bytes_.end(), b, b + n);
        return *this;
    }
    std::vector<std::uint8_t> bytes_;
};

// An EVENT_RECORD that owns its payload (the record's UserData points into `payload`).
struct SyntheticRecord {
    EVENT_RECORD record{};
    std::vector<std::uint8_t> payload;
    const EVENT_RECORD& get() {
        record.UserData = payload.empty() ? nullptr : payload.data();
        record.UserDataLength = static_cast<USHORT>(payload.size());
        return record;
    }
};

inline SyntheticRecord classicRecord(const GUID& eventClass, std::uint8_t opcode, std::uint8_t version, std::int64_t qpcTicks,
                                     const Payload& p, std::uint32_t headerPid = 0, std::uint32_t headerTid = 0, std::uint16_t cpu = 0) {
    SyntheticRecord r;
    r.payload = p.bytes();
    r.record.EventHeader.ProviderId = eventClass;
    r.record.EventHeader.EventDescriptor.Opcode = opcode;
    r.record.EventHeader.EventDescriptor.Version = version;
    r.record.EventHeader.Flags = EVENT_HEADER_FLAG_CLASSIC_HEADER | EVENT_HEADER_FLAG_64_BIT_HEADER;
    r.record.EventHeader.TimeStamp.QuadPart = qpcTicks;
    r.record.EventHeader.ProcessId = headerPid;
    r.record.EventHeader.ThreadId = headerTid;
    r.record.BufferContext.ProcessorIndex = cpu;
    return r;
}

inline SyntheticRecord manifestRecord(const GUID& provider, std::uint16_t id, std::uint8_t version, std::int64_t qpcTicks,
                                      const Payload& p, std::uint32_t headerPid = 0, std::uint32_t headerTid = 0) {
    SyntheticRecord r;
    r.payload = p.bytes();
    r.record.EventHeader.ProviderId = provider;
    r.record.EventHeader.EventDescriptor.Id = id;
    r.record.EventHeader.EventDescriptor.Version = version;
    r.record.EventHeader.Flags = EVENT_HEADER_FLAG_64_BIT_HEADER;
    r.record.EventHeader.TimeStamp.QuadPart = qpcTicks;
    r.record.EventHeader.ProcessId = headerPid;
    r.record.EventHeader.ThreadId = headerTid;
    return r;
}

// ---- payload layouts as reported by TDH on Windows 11 build 26300 (see docs\validation\B3-detailed.md) ----
inline SyntheticRecord cswitchRecord(double ms, std::uint16_t cpu, std::uint32_t newTid, std::uint32_t oldTid, std::uint8_t oldState) {
    Payload p;   // v2: NewThreadId OldThreadId NewPrio OldPrio PrevCState Spare WaitReason WaitMode OldState IdealProc WaitTime Reserved
    p.u32(newTid).u32(oldTid).u8(8).u8(8).u8(0).u8(0).u8(0).u8(0).u8(oldState).u8(0).u32(0).u32(0);
    return classicRecord(kClassThread, 36, 2, msToTicks(ms), p, 0, 0, cpu);
}
inline SyntheticRecord readyRecord(double ms, std::uint32_t tid) {
    Payload p;   // v2: TThreadId AdjustReason AdjustIncrement Flag Reserved
    p.u32(tid).u8(0).u8(0).u8(0).u8(0);
    return classicRecord(kClassThread, 50, 2, msToTicks(ms), p);
}
inline SyntheticRecord threadStartRecord(double ms, std::uint32_t pid, std::uint32_t tid, std::uint8_t opcode = 1) {
    Payload p;   // v2: ProcessId TThreadId 7 pointers SubProcessTag
    p.u32(pid).u32(tid);
    for (int i = 0; i < 7; ++i) p.ptr(0x1000 + static_cast<std::uint64_t>(i));
    p.u32(0);
    return classicRecord(kClassThread, opcode, 2, msToTicks(ms), p);
}
inline SyntheticRecord diskIoRecord(double ms, bool write, std::uint32_t bytes, std::uint64_t latencyTicks, std::uint64_t fileObject,
                                    std::uint64_t irp, std::uint32_t issuingTid) {
    Payload p;   // v3: DiskNumber IrpFlags TransferSize Reserved ByteOffset FileObject Irp HighResResponseTime IssuingThreadId
    p.u32(0).u32(0).u32(bytes).u32(0).u64(0).ptr(fileObject).ptr(irp).u64(latencyTicks).u32(issuingTid);
    return classicRecord(kClassDiskIo, write ? 11 : 10, 3, msToTicks(ms), p);
}
inline SyntheticRecord fileIoRecord(double ms, bool write, std::uint32_t bytes, std::uint64_t fileObject, std::uint64_t irp,
                                    std::uint32_t tid, std::uint32_t headerPid) {
    Payload p;   // v3: Offset IrpPtr FileObject FileKey TTID IoSize IoFlags
    p.u64(0).ptr(irp).ptr(fileObject).ptr(0xF11E).u32(tid).u32(bytes).u32(0);
    return classicRecord(kClassFileIo, write ? 68 : 67, 3, msToTicks(ms), p, headerPid, tid);
}
inline SyntheticRecord hardFaultRecord(double ms, std::uint32_t tid, std::uint32_t bytes) {
    Payload p;   // v2: InitialTime ReadOffset VirtualAddress FileObject TThreadId ByteCount
    p.u64(0).u64(0).ptr(0x7000).ptr(0xF11E).u32(tid).u32(bytes);
    return classicRecord(kClassPageFault, 32, 2, msToTicks(ms), p);
}
inline SyntheticRecord sampleRecord(double ms, std::uint32_t tid) {
    Payload p;   // v2: InstructionPointer ThreadId Count Reserved
    p.ptr(0x7FF600001000).u32(tid).u16(1).u16(0);
    return classicRecord(kClassPerfInfo, 46, 2, msToTicks(ms), p);
}
inline SyntheticRecord manifestFileRecord(double ms, bool write, std::uint32_t bytes, std::uint64_t fileObject, std::uint64_t irp,
                                          std::uint32_t issuingTid, std::uint32_t headerPid) {
    Payload p;   // Kernel-File v1: ByteOffset Irp FileObject FileKey IssuingThreadId IOSize IOFlags ExtraFlags
    p.u64(0).ptr(irp).ptr(fileObject).ptr(0xF11E).u32(issuingTid).u32(bytes).u32(0).u32(0);
    return manifestRecord(kProviderKernelFile, write ? 16 : 15, 1, msToTicks(ms), p, headerPid, issuingTid);
}
inline SyntheticRecord manifestDiskRecord(double ms, bool write, std::uint32_t bytes, std::uint64_t latencyTicks, std::uint64_t fileObject,
                                          std::uint64_t irp) {
    Payload p;   // Kernel-Disk v0: DiskNumber IrpFlags TransferSize Reserved ByteOffset FileObject IORequestPacket HighResResponseTime
    p.u32(0).u32(0).u32(bytes).u32(0).u64(0).ptr(fileObject).ptr(irp).u64(latencyTicks);
    return manifestRecord(kProviderKernelDisk, write ? 11 : 10, 0, msToTicks(ms), p);
}
inline SyntheticRecord manifestThreadRecord(double ms, bool start, std::uint32_t pid, std::uint32_t tid) {
    Payload p;   // Kernel-Process v1: ProcessID ThreadID 7 pointers SubProcessTag (+CycleTime for stop, not needed)
    p.u32(pid).u32(tid);
    for (int i = 0; i < 7; ++i) p.ptr(0x2000 + static_cast<std::uint64_t>(i));
    p.u32(0);
    return manifestRecord(kProviderKernelProcess, start ? 3 : 4, 1, msToTicks(ms), p);
}

// ---- aggregator event builders ----
inline EtwEvent cs(double ms, std::uint32_t cpu, std::uint32_t newTid, std::uint32_t oldTid, std::uint8_t oldState = kThreadStateWaiting) {
    EtwEvent e;
    e.kind = EtwEventKind::ContextSwitch;
    e.origin = EtwOrigin::Kernel;
    e.timestampNs = msToNs(ms);
    e.cpu = cpu;
    e.tid = newTid;
    e.tid2 = oldTid;
    e.state = oldState;
    return e;
}
inline EtwEvent ready(double ms, std::uint32_t tid) {
    EtwEvent e;
    e.kind = EtwEventKind::ReadyThread;
    e.origin = EtwOrigin::Kernel;
    e.timestampNs = msToNs(ms);
    e.tid = tid;
    return e;
}
inline EtwEvent threadStart(double ms, std::uint32_t pid, std::uint32_t tid) {
    EtwEvent e;
    e.kind = EtwEventKind::ThreadStart;
    e.timestampNs = msToNs(ms);
    e.pid = pid;
    e.tid = tid;
    return e;
}
inline EtwEvent threadEnd(double ms, std::uint32_t pid, std::uint32_t tid) {
    EtwEvent e = threadStart(ms, pid, tid);
    e.kind = EtwEventKind::ThreadEnd;
    return e;
}
inline EtwEvent disk(double ms, EtwOrigin origin, bool write, std::uint64_t bytes, std::uint64_t latencyTicks, std::uint32_t tid,
                     std::uint64_t fileObject = 0, std::uint64_t irp = 0) {
    EtwEvent e;
    e.kind = EtwEventKind::DiskIo;
    e.origin = origin;
    e.timestampNs = msToNs(ms);
    e.write = write;
    e.bytes = bytes;
    e.latencyTicks = latencyTicks;
    e.tid = tid;
    e.fileObject = fileObject;
    e.irp = irp;
    return e;
}
inline EtwEvent file(double ms, EtwOrigin origin, bool write, std::uint64_t bytes, std::uint32_t pid, std::uint32_t tid,
                     std::uint64_t fileObject = 0, std::uint64_t irp = 0) {
    EtwEvent e;
    e.kind = EtwEventKind::FileIo;
    e.origin = origin;
    e.timestampNs = msToNs(ms);
    e.write = write;
    e.bytes = bytes;
    e.pid = pid;
    e.tid = tid;
    e.fileObject = fileObject;
    e.irp = irp;
    return e;
}
inline EtwEvent hardFault(double ms, std::uint32_t tid, std::uint64_t bytes) {
    EtwEvent e;
    e.kind = EtwEventKind::HardFault;
    e.origin = EtwOrigin::Kernel;
    e.timestampNs = msToNs(ms);
    e.tid = tid;
    e.bytes = bytes;
    return e;
}

inline const EtwRow* findRow(const std::vector<EtwRow>& rows, const std::string& metric, const std::string& entity, double startMs = -1) {
    for (const auto& r : rows)
        if (r.metricId == metric && r.entityId == entity && (startMs < 0 || r.startNs == msToNs(startMs))) return &r;
    return nullptr;
}
inline std::size_t countRows(const std::vector<EtwRow>& rows, const std::string& metric) {
    std::size_t n = 0;
    for (const auto& r : rows)
        if (r.metricId == metric) ++n;
    return n;
}

// ---- the scripted ETW ----
class ScriptedEtwApi final : public IEtwApi {
public:
    struct Script {
        std::map<std::string, unsigned long> startFailure;       // session-name prefix -> Win32 error
        std::map<std::string, unsigned long> enableFailure;      // provider label -> Win32 error (always)
        std::set<std::string> pidFilterRejected;                 // provider label -> rejects the PID filter with 87
        unsigned long setFlagsFailure = 0;
        unsigned long openFailure = 0;
        unsigned long privilege = 0;                             // enableSystemProfilePrivilege result
        std::vector<unsigned long> setFlagsResults;              // consumed in order when non-empty (0 = ok)
        EtwSessionStats stats{};
        std::vector<std::uint32_t> threads;
        unsigned long queryFailure = 0;
        bool processTraceReturnsImmediately = false;
        bool ignoreStop = false;                                 // stopSession reports success but the consumer keeps blocking
    };

    explicit ScriptedEtwApi(Script script = {}) : script_(std::move(script)) {}

    EtwCall startSession(const EtwSessionSpec& spec, TRACEHANDLE& handle) override {
        log("startSession:" + spec.name);
        for (const auto& [prefix, code] : script_.startFailure)
            if (spec.name.rfind(prefix, 0) == 0) return etwCall(code);
        std::lock_guard<std::mutex> lock(mutex_);
        running_.insert(spec.name);
        handle = nextHandle_++;
        handleToName_[handle] = spec.name;
        specs_.push_back(spec);
        return {};
    }
    EtwCall setSystemFlags(TRACEHANDLE, const std::array<unsigned long, 8>& masks) override {
        log("setSystemFlags:" + std::to_string(masks[0]));
        lastMasks_.push_back(masks[0]);
        if (!script_.setFlagsResults.empty()) {
            const auto code = script_.setFlagsResults.front();
            script_.setFlagsResults.erase(script_.setFlagsResults.begin());
            return etwCall(code);
        }
        return etwCall(script_.setFlagsFailure);
    }
    EtwCall enableProvider(TRACEHANDLE, const EtwProviderEnable& enable) override {
        log(std::string("enableProvider:") + enable.label + (enable.pidFilter.empty() ? "" : ":pidfilter"));
        enables_.push_back(enable);
        if (!enable.pidFilter.empty() && script_.pidFilterRejected.count(enable.label)) return etwCall(87);
        const auto it = script_.enableFailure.find(enable.label);
        return it == script_.enableFailure.end() ? EtwCall{} : etwCall(it->second);
    }
    EtwCall querySession(const std::string& name, EtwSessionStats& stats) override {
        log("querySession:" + name);
        if (script_.queryFailure) return etwCall(script_.queryFailure);
        stats = script_.stats;
        return {};
    }
    EtwCall stopSession(const std::string& name) override {
        log("stopSession:" + name);
        std::lock_guard<std::mutex> lock(mutex_);
        if (running_.erase(name) == 0) return etwCall(4201);     // ERROR_WMI_INSTANCE_NOT_FOUND
        if (!script_.ignoreStop)
            for (const auto& [h, n] : handleToName_)
                if (n == name) ended_.insert(h);
        cv_.notify_all();
        return {};
    }
    EtwCall openTrace(const std::string& name, EtwRecordCallback callback, TRACEHANDLE& traceHandle) override {
        log("openTrace:" + name);
        if (script_.openFailure) return etwCall(script_.openFailure);
        std::lock_guard<std::mutex> lock(mutex_);
        traceHandle = nextHandle_++;
        handleToName_[traceHandle] = name;
        callbacks_[name] = std::move(callback);
        return {};
    }
    unsigned long processTrace(TRACEHANDLE traceHandle) override {
        log("processTrace:" + std::to_string(traceHandle));
        std::unique_lock<std::mutex> lock(mutex_);
        if (script_.processTraceReturnsImmediately) return 0;
        cv_.wait(lock, [&] { return ended_.count(traceHandle) != 0; });
        return 0;
    }
    EtwCall closeTrace(TRACEHANDLE traceHandle) override {
        log("closeTrace:" + std::to_string(traceHandle));
        std::lock_guard<std::mutex> lock(mutex_);
        ended_.insert(traceHandle);
        cv_.notify_all();
        return {};
    }
    EtwCall enableSystemProfilePrivilege() override {
        log("enablePrivilege");
        return etwCall(script_.privilege);
    }
    std::vector<std::uint32_t> listThreads(std::uint32_t) override { return script_.threads; }
    Result<std::vector<std::string>> listSessions(std::string_view prefix) override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> out;
        for (const auto& n : running_)
            if (n.rfind(std::string(prefix), 0) == 0) out.push_back(n);
        return out;
    }

    // Test control -----------------------------------------------------------------------------------------------
    // Delivers one record to the consumer opened for `session`, as ProcessTrace would on its own thread.
    void deliver(const std::string& session, const EVENT_RECORD& record) {
        EtwRecordCallback cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cb = callbacks_[session];
        }
        if (cb) cb(record);
    }
    std::vector<std::string> calls() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return calls_;
    }
    std::size_t callCount(const std::string& prefix) const {
        std::size_t n = 0;
        for (const auto& c : calls())
            if (c.rfind(prefix, 0) == 0) ++n;
        return n;
    }
    std::vector<std::string> running() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return {running_.begin(), running_.end()};
    }
    std::vector<EtwProviderEnable> enables() const { return enables_; }
    std::vector<unsigned long> flagMasks() const { return lastMasks_; }
    std::vector<EtwSessionSpec> specs() const { return specs_; }
    // Index of the first call that starts with `prefix`, or -1.
    int indexOf(const std::string& prefix) const {
        const auto c = calls();
        for (std::size_t i = 0; i < c.size(); ++i)
            if (c[i].rfind(prefix, 0) == 0) return static_cast<int>(i);
        return -1;
    }

private:
    void log(std::string call) {
        std::lock_guard<std::mutex> lock(mutex_);
        calls_.push_back(std::move(call));
    }
    Script script_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::string> calls_;
    std::set<std::string> running_;
    std::set<TRACEHANDLE> ended_;
    std::map<TRACEHANDLE, std::string> handleToName_;
    std::map<std::string, EtwRecordCallback> callbacks_;
    std::vector<EtwProviderEnable> enables_;
    std::vector<unsigned long> lastMasks_;
    std::vector<EtwSessionSpec> specs_;
    TRACEHANDLE nextHandle_ = 100;
};

// Forwards to another IEtwApi (the real one in the *_real tests) and records every call, to prove "no retry".
class CountingEtwApi final : public IEtwApi {
public:
    explicit CountingEtwApi(std::unique_ptr<IEtwApi> inner) : inner_(std::move(inner)) {}
    EtwCall startSession(const EtwSessionSpec& spec, TRACEHANDLE& handle) override {
        note("startSession:" + spec.name);
        return inner_->startSession(spec, handle);
    }
    EtwCall setSystemFlags(TRACEHANDLE handle, const std::array<unsigned long, 8>& masks) override {
        note("setSystemFlags");
        return inner_->setSystemFlags(handle, masks);
    }
    EtwCall enableProvider(TRACEHANDLE handle, const EtwProviderEnable& enable) override {
        note("enableProvider:" + enable.label);
        return inner_->enableProvider(handle, enable);
    }
    EtwCall querySession(const std::string& name, EtwSessionStats& stats) override {
        note("querySession:" + name);
        return inner_->querySession(name, stats);
    }
    EtwCall stopSession(const std::string& name) override {
        note("stopSession:" + name);
        return inner_->stopSession(name);
    }
    EtwCall openTrace(const std::string& name, EtwRecordCallback callback, TRACEHANDLE& traceHandle) override {
        note("openTrace:" + name);
        return inner_->openTrace(name, std::move(callback), traceHandle);
    }
    unsigned long processTrace(TRACEHANDLE traceHandle) override { return inner_->processTrace(traceHandle); }
    EtwCall closeTrace(TRACEHANDLE traceHandle) override {
        note("closeTrace");
        return inner_->closeTrace(traceHandle);
    }
    EtwCall enableSystemProfilePrivilege() override {
        note("enablePrivilege");
        return inner_->enableSystemProfilePrivilege();
    }
    std::vector<std::uint32_t> listThreads(std::uint32_t pid) override { return inner_->listThreads(pid); }
    Result<std::vector<std::string>> listSessions(std::string_view prefix) override { return inner_->listSessions(prefix); }
    std::size_t count(const std::string& prefix) const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t n = 0;
        for (const auto& c : calls_)
            if (c.rfind(prefix, 0) == 0) ++n;
        return n;
    }

private:
    void note(std::string c) {
        std::lock_guard<std::mutex> lock(mutex_);
        calls_.push_back(std::move(c));
    }
    std::unique_ptr<IEtwApi> inner_;
    mutable std::mutex mutex_;
    std::vector<std::string> calls_;
};

}  // namespace ludoris::capture::etw::testing
