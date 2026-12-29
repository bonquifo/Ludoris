#include "etw_decoder.h"

#include "../../platform/text.h"

#include <tdh.h>

#include <algorithm>
#include <cstring>

namespace ludoris::capture::etw {

namespace {

constexpr std::size_t kMaxProblems = 16;

std::size_t hashGuid(const GUID& g) {
    std::uint64_t a, b;
    std::memcpy(&a, &g, 8);
    std::memcpy(&b, reinterpret_cast<const unsigned char*>(&g) + 8, 8);
    return static_cast<std::size_t>(a * 0x9E3779B97F4A7C15ull ^ (b + 0x7F4A7C15ull + (a << 6) + (a >> 2)));
}

// Size in bytes of a fixed-size TDH input type, 0 when the size is not fixed.
std::uint8_t fixedSize(USHORT inType, bool pointer64) {
    switch (inType) {
    case TDH_INTYPE_INT8:
    case TDH_INTYPE_UINT8: return 1;
    case TDH_INTYPE_INT16:
    case TDH_INTYPE_UINT16: return 2;
    case TDH_INTYPE_INT32:
    case TDH_INTYPE_UINT32:
    case TDH_INTYPE_HEXINT32:
    case TDH_INTYPE_BOOLEAN:
    case TDH_INTYPE_FLOAT: return 4;
    case TDH_INTYPE_INT64:
    case TDH_INTYPE_UINT64:
    case TDH_INTYPE_HEXINT64:
    case TDH_INTYPE_DOUBLE:
    case TDH_INTYPE_FILETIME: return 8;
    case TDH_INTYPE_POINTER:
    case TDH_INTYPE_SIZET: return pointer64 ? 8 : 4;
    case TDH_INTYPE_GUID:
    case TDH_INTYPE_SYSTEMTIME: return 16;
    default: return 0;
    }
}

bool isIntegerType(USHORT inType) {
    switch (inType) {
    case TDH_INTYPE_INT8: case TDH_INTYPE_UINT8: case TDH_INTYPE_INT16: case TDH_INTYPE_UINT16:
    case TDH_INTYPE_INT32: case TDH_INTYPE_UINT32: case TDH_INTYPE_HEXINT32: case TDH_INTYPE_INT64:
    case TDH_INTYPE_UINT64: case TDH_INTYPE_HEXINT64: case TDH_INTYPE_POINTER: case TDH_INTYPE_SIZET:
        return true;
    default: return false;
    }
}

std::uint64_t readLe(const std::uint8_t* p, std::uint8_t size) {
    std::uint64_t v = 0;
    std::memcpy(&v, p, size);   // little-endian host
    return v;
}

constexpr std::size_t kMaxStringChars = 1024;

// A null-terminated string at the end of a payload, never read past it and cut at kMaxStringChars.
std::wstring readString(const std::uint8_t* p, std::size_t bytes, bool wide) {
    std::wstring out;
    if (wide) {
        for (std::size_t i = 0; i + 1 < bytes && out.size() < kMaxStringChars; i += 2) {
            const auto c = static_cast<wchar_t>(p[i] | (p[i + 1] << 8));
            if (c == 0) break;
            out.push_back(c);
        }
    } else {
        for (std::size_t i = 0; i < bytes && out.size() < kMaxStringChars && p[i] != 0; ++i) out.push_back(static_cast<wchar_t>(p[i]));
    }
    return out;
}

using Ids = std::initializer_list<std::uint16_t>;

// Payload of the classic CSwitch event: NewThreadId u32 @0, OldThreadId u32 @4, NewThreadPriority i8 @8, OldThreadPriority i8 @9,
// PreviousCState u8 @10, SpareByte i8 @11, OldThreadWaitReason i8 @12, OldThreadWaitMode i8 @13, OldThreadState i8 @14,
// OldThreadWaitIdealProcessor i8 @15, NewThreadWaitTime u32 @16, Reserved u32 @20.
constexpr std::uint32_t kCSwitchBytes = 24;
constexpr std::uint64_t kMaxThreadStateValue = 8;   // Initialized .. GateWaitObsolete/WaitingForProcessInSwap

EtwEventSpec spec(const GUID& g, bool classic, std::uint16_t selector, EtwOrigin origin, EtwEventKind kind, bool write,
                  bool pidFromHeader, std::string label, std::vector<EtwFieldSpec> fields) {
    return EtwEventSpec{g, classic, selector, origin, kind, write, pidFromHeader, std::move(label), std::move(fields)};
}

std::vector<EtwEventSpec> buildSpecs() {
    using R = FieldRole;
    const auto M = EtwOrigin::Manifest;
    const auto K = EtwOrigin::Kernel;
    std::vector<EtwEventSpec> s;
    // ---- Tier U: manifest providers (ids and property names verified with TDH on this OS build) ----
    // Kernel-File: 15 Read, 16 Write. v0 has ThreadId, v1 has IssuingThreadId.
    for (const std::uint16_t id : Ids{15, 16})
        s.push_back(spec(kProviderKernelFile, false, id, M, EtwEventKind::FileIo, id == 16, true, id == 16 ? "Kernel-File Write" : "Kernel-File Read",
                         {{R::Tid, {L"IssuingThreadId", L"ThreadId"}, false}, {R::Bytes, {L"IOSize"}, true},
                          {R::FileObject, {L"FileObject"}, false}, {R::Irp, {L"Irp"}, false}}));
    // Kernel-Disk: 10 DiskRead, 11 DiskWrite. No issuing thread or process in the payload.
    for (const std::uint16_t id : Ids{10, 11})
        s.push_back(spec(kProviderKernelDisk, false, id, M, EtwEventKind::DiskIo, id == 11, false, id == 11 ? "Kernel-Disk Write" : "Kernel-Disk Read",
                         {{R::Bytes, {L"TransferSize"}, true}, {R::Latency, {L"HighResResponseTime"}, false},
                          {R::FileObject, {L"FileObject"}, false}, {R::Irp, {L"IORequestPacket"}, false}}));
    // Kernel-Process: 2 ProcessStop, 3 ThreadStart, 4 ThreadStop.
    s.push_back(spec(kProviderKernelProcess, false, 2, M, EtwEventKind::ProcessEnd, false, false, "Kernel-Process ProcessStop",
                     {{R::Pid, {L"ProcessID"}, true}}));
    s.push_back(spec(kProviderKernelProcess, false, 3, M, EtwEventKind::ThreadStart, false, false, "Kernel-Process ThreadStart",
                     {{R::Pid, {L"ProcessID"}, true}, {R::Tid, {L"ThreadID"}, true}}));
    s.push_back(spec(kProviderKernelProcess, false, 4, M, EtwEventKind::ThreadEnd, false, false, "Kernel-Process ThreadStop",
                     {{R::Pid, {L"ProcessID"}, true}, {R::Tid, {L"ThreadID"}, true}}));
    // Kernel-Memory: 5 WorkingSetOutSwap/Stop (the only per-process memory event of this provider).
    s.push_back(spec(kProviderKernelMemory, false, 5, M, EtwEventKind::WorkingSetOut, false, false, "Kernel-Memory WorkingSetOutSwap Stop",
                     {{R::Pid, {L"ProcessId"}, true}, {R::Bytes, {L"PagesProcessed"}, true}}));
    // ---- Tier K/P: classic kernel events (system logger session), decoded through the same TDH path ----
    for (const std::uint16_t op : Ids{1, 3})
        s.push_back(spec(kClassThread, true, op, K, EtwEventKind::ThreadStart, false, false, op == 1 ? "Thread Start" : "Thread DCStart",
                         {{R::Pid, {L"ProcessId"}, true}, {R::Tid, {L"TThreadId"}, true},
                          {R::Address, {L"Win32StartAddr", L"StartAddr"}, false}, {R::Name, {L"ThreadName"}, false}}));
    for (const std::uint16_t op : Ids{2, 4})
        s.push_back(spec(kClassThread, true, op, K, EtwEventKind::ThreadEnd, false, false, op == 2 ? "Thread End" : "Thread DCEnd",
                         {{R::Pid, {L"ProcessId"}, true}, {R::Tid, {L"TThreadId"}, true}}));
    s.push_back(spec(kClassThread, true, 36, K, EtwEventKind::ContextSwitch, false, false, "Thread CSwitch",
                     {{R::Tid, {L"NewThreadId"}, true}, {R::Tid2, {L"OldThreadId"}, true}, {R::State, {L"OldThreadState"}, false}}));
    s.push_back(spec(kClassThread, true, 50, K, EtwEventKind::ReadyThread, false, false, "Thread ReadyThread",
                     {{R::Tid, {L"TThreadId"}, true}}));
    for (const std::uint16_t op : Ids{2, 4})
        s.push_back(spec(kClassProcess, true, op, K, EtwEventKind::ProcessEnd, false, false, op == 2 ? "Process End" : "Process DCEnd",
                         {{R::Pid, {L"ProcessId"}, true}}));
    for (const std::uint16_t op : Ids{10, 11})
        s.push_back(spec(kClassDiskIo, true, op, K, EtwEventKind::DiskIo, op == 11, false, op == 11 ? "DiskIo Write" : "DiskIo Read",
                         {{R::Bytes, {L"TransferSize"}, true}, {R::Latency, {L"HighResResponseTime"}, false},
                          {R::FileObject, {L"FileObject"}, false}, {R::Irp, {L"Irp"}, false}, {R::Tid, {L"IssuingThreadId"}, false}}));
    for (const std::uint16_t op : Ids{67, 68})
        s.push_back(spec(kClassFileIo, true, op, K, EtwEventKind::FileIo, op == 68, true, op == 68 ? "FileIo Write" : "FileIo Read",
                         {{R::Tid, {L"TTID"}, false}, {R::Bytes, {L"IoSize"}, true}, {R::FileObject, {L"FileObject"}, false},
                          {R::Irp, {L"IrpPtr"}, false}}));
    s.push_back(spec(kClassPageFault, true, 32, K, EtwEventKind::HardFault, false, false, "PageFault HardFault",
                     {{R::Tid, {L"TThreadId"}, true}, {R::Bytes, {L"ByteCount"}, true}}));
    s.push_back(spec(kClassPerfInfo, true, 46, K, EtwEventKind::CpuSample, false, false, "PerfInfo SampledProfile",
                     {{R::Tid, {L"ThreadId"}, true}, {R::Address, {L"InstructionPointer"}, false}}));
    // ---- library loads, memory requests, thread names and opened files (GAME_INSIGHT_PLAN WP5) ----
    for (const std::uint16_t op : Ids{10, 3})
        s.push_back(spec(kClassImage, true, op, K, EtwEventKind::ImageLoad, false, false, op == 10 ? "Image Load" : "Image DCStart",
                         {{R::Address, {L"ImageBase"}, true}, {R::Bytes, {L"ImageSize"}, true}, {R::Pid, {L"ProcessId"}, true},
                          {R::Name, {L"FileName"}, true}}));
    s.push_back(spec(kClassImage, true, 2, K, EtwEventKind::ImageUnload, false, false, "Image Unload",
                     {{R::Address, {L"ImageBase"}, true}, {R::Pid, {L"ProcessId"}, true}}));
    for (const std::uint16_t op : Ids{98, 99})
        s.push_back(spec(kClassPageFault, true, op, K, EtwEventKind::VirtualAlloc, false, false,
                         op == 98 ? "PageFault VirtualAlloc" : "PageFault VirtualFree",
                         {{R::Address, {L"BaseAddress"}, true}, {R::Bytes, {L"RegionSize"}, true}, {R::Pid, {L"ProcessId"}, true},
                          {R::Flags, {L"Flags"}, true}}));
    s.push_back(spec(kClassThread, true, 72, K, EtwEventKind::ThreadName, false, false, "Thread SetName",
                     {{R::Pid, {L"ProcessId"}, true}, {R::Tid, {L"ThreadId", L"TThreadId"}, true}, {R::Name, {L"ThreadName"}, true}}));
    s.push_back(spec(kClassFileIo, true, 64, K, EtwEventKind::FileCreate, false, true, "FileIo Create",
                     {{R::Tid, {L"TTID"}, false}, {R::FileObject, {L"FileObject"}, true}, {R::Options, {L"CreateOptions"}, false},
                      {R::Name, {L"OpenPath"}, true}}));
    for (const std::uint16_t id : Ids{5, 6})
        s.push_back(spec(kProviderKernelProcess, false, id, M, id == 5 ? EtwEventKind::ImageLoad : EtwEventKind::ImageUnload, false, false,
                         id == 5 ? "Kernel-Process ImageLoad" : "Kernel-Process ImageUnload",
                         {{R::Address, {L"ImageBase"}, true}, {R::Bytes, {L"ImageSize"}, false}, {R::Pid, {L"ProcessID"}, true},
                          {R::Name, {L"ImageName"}, false}}));
    s.push_back(spec(kProviderKernelFile, false, 12, M, EtwEventKind::FileCreate, false, true, "Kernel-File Create",
                     {{R::Tid, {L"IssuingThreadId", L"ThreadId"}, false}, {R::FileObject, {L"FileObject"}, true},
                      {R::Options, {L"CreateOptions"}, false}, {R::Name, {L"FileName"}, true}}));
    return s;
}

}  // namespace

const std::vector<EtwEventSpec>& etwEventSpecs() {
    static const std::vector<EtwEventSpec> specs = buildSpecs();
    return specs;
}

std::size_t EtwDecoder::KeyHash::operator()(const Key& k) const {
    return hashGuid(k.provider) ^ (static_cast<std::size_t>(k.selector) << 20) ^ (static_cast<std::size_t>(k.version) << 12) ^ k.flags;
}
std::size_t EtwDecoder::SpecKeyHash::operator()(const SpecKey& k) const {
    return hashGuid(k.provider) ^ (static_cast<std::size_t>(k.selector) << 20) ^ (k.classic ? 1u : 0u);
}

EtwDecoder::EtwDecoder() {
    for (const auto& s : etwEventSpecs()) specs_.emplace(SpecKey{s.provider, s.selector, s.classic}, &s);
}

void EtwDecoder::noteProblem(const EtwEventSpec& spec, const EVENT_RECORD& record, const std::string& what) {
    ++stats_.schemaErrors;
    const std::string text = spec.label + " v" + std::to_string(record.EventHeader.EventDescriptor.Version) + ": " + what;
    if (stats_.schemaProblems.size() < kMaxProblems &&
        std::find(stats_.schemaProblems.begin(), stats_.schemaProblems.end(), text) == stats_.schemaProblems.end())
        stats_.schemaProblems.push_back(text);
}

EtwDecoder::Plan EtwDecoder::buildPlan(const EtwEventSpec& spec, const EVENT_RECORD& record) {
    Plan plan;
    plan.spec = &spec;
    ULONG size = 0;
    ULONG rc = TdhGetEventInformation(const_cast<PEVENT_RECORD>(&record), 0, nullptr, nullptr, &size);
    std::vector<std::uint8_t> buffer;
    if (rc == ERROR_INSUFFICIENT_BUFFER && size > 0) {
        buffer.resize(size);
        rc = TdhGetEventInformation(const_cast<PEVENT_RECORD>(&record), 0, nullptr, reinterpret_cast<PTRACE_EVENT_INFO>(buffer.data()), &size);
    }
    if (rc != ERROR_SUCCESS || buffer.empty()) {
        noteProblem(spec, record, "TdhGetEventInformation returned " + std::to_string(rc));
        // Observed on Windows 11 build 26300: the classic CSwitch event is version 5 and TDH has no schema for it
        // (ERROR_NOT_FOUND), although the payload is the documented 24-byte CSwitch layout. Without a decoder no thread
        // would ever be seen running. The documented fixed offsets are used instead, only for this event, only when the
        // payload is at least that long, and the fallback stays visible in the schema problems of the stop report.
        if (rc == ERROR_NOT_FOUND && spec.classic && spec.kind == EtwEventKind::ContextSwitch && record.UserDataLength >= kCSwitchBytes) {
            plan.valid = true;
            plan.fixedLayout = true;
            plan.slots[static_cast<std::size_t>(FieldRole::Tid)] = Slot{true, 0, 4};     // NewThreadId
            plan.slots[static_cast<std::size_t>(FieldRole::Tid2)] = Slot{true, 4, 4};    // OldThreadId
            plan.slots[static_cast<std::size_t>(FieldRole::State)] = Slot{true, 14, 1};  // OldThreadState
        }
        return plan;
    }
    const auto* info = reinterpret_cast<const TRACE_EVENT_INFO*>(buffer.data());
    const bool pointer64 = (record.EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) == 0;

    struct Located {
        std::wstring name;
        std::uint32_t offset;
        std::uint8_t size;          // 0 marks a null-terminated string
        bool wide = true;
    };
    std::vector<Located> located;
    std::uint32_t offset = 0;
    for (ULONG i = 0; i < info->TopLevelPropertyCount; ++i) {
        const auto& prop = info->EventPropertyInfoArray[i];
        if (prop.Flags & (PropertyStruct | PropertyParamCount | PropertyParamLength | PropertyParamFixedLength | PropertyParamFixedCount))
            break;
        if (prop.count > 1) break;
        const std::uint8_t sz = fixedSize(prop.nonStructType.InType, pointer64);
        const auto* name = reinterpret_cast<const wchar_t*>(buffer.data() + prop.NameOffset);
        const USHORT type = prop.nonStructType.InType;
        if (type == TDH_INTYPE_UNICODESTRING || type == TDH_INTYPE_ANSISTRING)
            located.push_back({name, offset, 0, type == TDH_INTYPE_UNICODESTRING});
        if (sz == 0) break;                                         // variable size: later offsets are unknown
        if (isIntegerType(prop.nonStructType.InType) && sz <= 8) located.push_back({name, offset, sz});
        offset += sz;
    }
    plan.valid = true;
    for (const auto& field : spec.fields) {
        bool found = false;
        for (const auto& wanted : field.names) {
            for (const auto& l : located) {
                if (_wcsicmp(l.name.c_str(), wanted.c_str()) != 0) continue;
                if ((field.role == FieldRole::Name) != (l.size == 0)) continue;
                auto& slot = plan.slots[static_cast<std::size_t>(field.role)];
                slot.wide = l.wide;
                slot.present = true;
                slot.offset = l.offset;
                slot.size = l.size;
                found = true;
                break;
            }
            if (found) break;
        }
        if (!found && field.required) {
            plan.valid = false;
            noteProblem(spec, record, "required property '" + toUtf8(field.names.front()) + "' not found at a fixed offset");
        }
    }
    return plan;
}

bool EtwDecoder::decode(const EVENT_RECORD& record, const SessionClock& clock, EtwOrigin expectedOrigin, EtwEvent& out) {
    const auto& h = record.EventHeader;
    const bool classic = (h.Flags & EVENT_HEADER_FLAG_CLASSIC_HEADER) != 0;
    const std::uint16_t selector = classic ? h.EventDescriptor.Opcode : h.EventDescriptor.Id;
    const auto found = specs_.find(SpecKey{h.ProviderId, selector, classic});
    if (found == specs_.end() || found->second->origin != expectedOrigin) {
        ++stats_.ignored;
        return false;
    }
    const EtwEventSpec& spec = *found->second;
    const bool pointer64 = (h.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) == 0;
    const Key key{h.ProviderId, selector, h.EventDescriptor.Version,
                  static_cast<std::uint8_t>((classic ? 1 : 0) | (pointer64 ? 2 : 0))};
    auto it = plans_.find(key);
    if (it == plans_.end()) it = plans_.emplace(key, buildPlan(spec, record)).first;
    const Plan& plan = it->second;
    if (!plan.valid) return false;                                  // already reported once

    const auto ts = clock.toElapsed(h.TimeStamp.QuadPart);
    if (!ts) {
        ++stats_.ignored;
        return false;
    }
    const auto* data = static_cast<const std::uint8_t*>(record.UserData);
    auto read = [&](FieldRole role, std::uint64_t& value) -> bool {
        const Slot& slot = plan.slots[static_cast<std::size_t>(role)];
        if (!slot.present) return false;
        if (data == nullptr || static_cast<std::uint64_t>(slot.offset) + slot.size > record.UserDataLength) return false;
        value = readLe(data + slot.offset, slot.size);
        return true;
    };
    EtwEvent e;
    e.kind = spec.kind;
    e.origin = spec.origin;
    e.timestampNs = ts.value().value;
    e.write = spec.write;
    e.cpu = record.BufferContext.ProcessorIndex;
    std::uint64_t v = 0;
    for (const auto& field : spec.fields) {
        if (field.role == FieldRole::Name) {
            const Slot& slot = plan.slots[static_cast<std::size_t>(FieldRole::Name)];
            if (slot.present && data && slot.offset < record.UserDataLength)
                e.name = readString(data + slot.offset, record.UserDataLength - slot.offset, slot.wide);
            continue;
        }
        if (!read(field.role, v)) {
            if (field.required && plan.slots[static_cast<std::size_t>(field.role)].present) {
                ++stats_.truncated;
                return false;
            }
            continue;
        }
        switch (field.role) {
        case FieldRole::Pid: e.pid = static_cast<std::uint32_t>(v); break;
        case FieldRole::Tid: e.tid = static_cast<std::uint32_t>(v); break;
        case FieldRole::Tid2: e.tid2 = static_cast<std::uint32_t>(v); break;
        case FieldRole::Bytes: e.bytes = v; break;
        case FieldRole::Latency: e.latencyTicks = v; break;
        case FieldRole::FileObject: e.fileObject = v; break;
        case FieldRole::Irp: e.irp = v; break;
        case FieldRole::State: e.state = static_cast<std::uint8_t>(v); break;
        case FieldRole::Address: e.address = v; break;
        case FieldRole::Flags: e.flags = static_cast<std::uint32_t>(v); break;
        case FieldRole::Options: e.options = static_cast<std::uint32_t>(v); break;
        case FieldRole::Name:
        case FieldRole::Count: break;
        }
    }
    if (spec.pidFromHeader) {
        e.pid = h.ProcessId;
        if (e.tid == 0) e.tid = h.ThreadId;
    }
    // A wake-up and a memory request are logged by the thread that made them.
    if (spec.kind == EtwEventKind::ReadyThread) e.tid2 = h.ThreadId;
    if (spec.kind == EtwEventKind::VirtualAlloc) e.tid = h.ThreadId;
    // A fixed-layout decode has no schema to vouch for it, so an implausible thread state is treated as a layout mismatch.
    if (plan.fixedLayout && spec.kind == EtwEventKind::ContextSwitch && e.state > kMaxThreadStateValue) {
        ++stats_.ignored;
        return false;
    }
    ++stats_.decoded;
    out = e;
    return true;
}

}  // namespace ludoris::capture::etw
