#include "etw_api.h"

#include "../../platform/text.h"
#include "../presentmon/etw_control.h"

#include <tlhelp32.h>

#include <algorithm>
#include <memory>
#include <mutex>

namespace ludoris::capture::etw {

namespace {

constexpr std::size_t kNameChars = 1024;

std::string systemMessage(unsigned long code) {
    wchar_t* buffer = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                   code, MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::string text;
    if (n > 0 && buffer) {
        std::wstring w(buffer, n);
        while (!w.empty() && (w.back() == L'\r' || w.back() == L'\n' || w.back() == L' ')) w.pop_back();
        text = toUtf8(w);
    }
    if (buffer) LocalFree(buffer);
    return text;
}

// EVENT_TRACE_PROPERTIES followed by room for the logger name and the (empty) log file name.
struct Properties {
    std::vector<unsigned char> bytes;
    explicit Properties(std::size_t nameChars = kNameChars)
        : bytes(sizeof(EVENT_TRACE_PROPERTIES) + 2 * nameChars * sizeof(wchar_t), 0) {
        auto* p = get();
        p->Wnode.BufferSize = static_cast<ULONG>(bytes.size());
        p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        p->LogFileNameOffset = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES) + nameChars * sizeof(wchar_t));
    }
    EVENT_TRACE_PROPERTIES* get() { return reinterpret_cast<EVENT_TRACE_PROPERTIES*>(bytes.data()); }
};

class RealEtwApi final : public IEtwApi {
public:
    EtwCall startSession(const EtwSessionSpec& spec, TRACEHANDLE& handle) override {
        const std::wstring name = fromUtf8(spec.name);
        Properties props;
        auto* p = props.get();
        p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        p->Wnode.ClientContext = 1;                       // QPC timestamps
        p->Wnode.Guid = spec.sessionGuid;
        p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE | (spec.systemLogger ? EVENT_TRACE_SYSTEM_LOGGER_MODE : 0);
        p->BufferSize = spec.bufferKb;
        p->MaximumBuffers = spec.maxBuffers;
        p->FlushTimer = spec.flushSeconds;
        TRACEHANDLE h = 0;
        const ULONG rc = StartTraceW(&h, name.c_str(), p);
        if (rc == ERROR_SUCCESS) handle = h;
        return etwCall(rc);
    }

    EtwCall setSystemFlags(TRACEHANDLE handle, const std::array<unsigned long, 8>& masks) override {
        std::array<ULONG, 8> m{};
        for (std::size_t i = 0; i < m.size(); ++i) m[i] = masks[i];
        return etwCall(TraceSetInformation(handle, TraceSystemTraceEnableFlagsInfo, m.data(), static_cast<ULONG>(sizeof(m))));
    }

    EtwCall enableProvider(TRACEHANDLE handle, const EtwProviderEnable& enable) override {
        std::vector<ULONG> pids(enable.pidFilter.begin(), enable.pidFilter.end());
        EVENT_FILTER_DESCRIPTOR descriptor{};
        ENABLE_TRACE_PARAMETERS params{};
        params.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        if (!pids.empty()) {
            descriptor.Ptr = reinterpret_cast<ULONGLONG>(pids.data());
            descriptor.Size = static_cast<ULONG>(pids.size() * sizeof(ULONG));
            descriptor.Type = EVENT_FILTER_TYPE_PID;
            params.EnableFilterDesc = &descriptor;
            params.FilterDescCount = 1;
        }
        return etwCall(EnableTraceEx2(handle, &enable.provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, enable.level,
                                      enable.matchAnyKeyword, 0, 0, &params));
    }

    EtwCall querySession(const std::string& name, EtwSessionStats& stats) override {
        Properties props;
        const std::wstring wname = fromUtf8(name);
        const ULONG rc = ControlTraceW(0, wname.c_str(), props.get(), EVENT_TRACE_CONTROL_QUERY);
        if (rc == ERROR_SUCCESS) {
            const auto* p = props.get();
            stats.eventsLost = p->EventsLost;
            stats.buffersLost = p->LogBuffersLost;
            stats.realTimeBuffersLost = p->RealTimeBuffersLost;
            stats.buffersWritten = p->BuffersWritten;
            stats.numberOfBuffers = p->NumberOfBuffers;
            stats.freeBuffers = p->FreeBuffers;
        }
        return etwCall(rc);
    }

    EtwCall stopSession(const std::string& name) override {
        Properties props;
        const std::wstring wname = fromUtf8(name);
        return etwCall(ControlTraceW(0, wname.c_str(), props.get(), EVENT_TRACE_CONTROL_STOP));
    }

    EtwCall openTrace(const std::string& name, EtwRecordCallback callback, TRACEHANDLE& traceHandle) override {
        auto context = std::make_unique<Context>();
        context->callback = std::move(callback);
        std::wstring wname = fromUtf8(name);
        EVENT_TRACE_LOGFILEW logfile{};
        logfile.LoggerName = wname.data();
        logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD | PROCESS_TRACE_MODE_RAW_TIMESTAMP;
        logfile.EventRecordCallback = &RealEtwApi::onRecord;
        logfile.Context = context.get();
        SetLastError(ERROR_SUCCESS);
        const TRACEHANDLE h = OpenTraceW(&logfile);
        if (h == INVALID_PROCESSTRACE_HANDLE) {
            const DWORD err = GetLastError();
            return etwCall(err == ERROR_SUCCESS ? ERROR_INVALID_HANDLE : err);
        }
        {
            std::lock_guard lock(mutex_);
            contexts_.push_back(std::move(context));      // alive until the api is destroyed (the callback may outlive CloseTrace briefly)
        }
        traceHandle = h;
        return {};
    }

    unsigned long processTrace(TRACEHANDLE traceHandle) override {
        TRACEHANDLE h = traceHandle;
        return ProcessTrace(&h, 1, nullptr, nullptr);
    }

    EtwCall closeTrace(TRACEHANDLE traceHandle) override {
        const ULONG rc = CloseTrace(traceHandle);
        return etwCall(rc == ERROR_CTX_CLOSE_PENDING ? ERROR_SUCCESS : rc);
    }

    EtwCall enableSystemProfilePrivilege() override {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return etwCall(GetLastError());
        UniqueToken guard{token};
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        if (!LookupPrivilegeValueW(nullptr, SE_SYSTEM_PROFILE_NAME, &tp.Privileges[0].Luid)) return etwCall(GetLastError());
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        if (!AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr)) return etwCall(GetLastError());
        return etwCall(GetLastError());                   // ERROR_NOT_ALL_ASSIGNED when the token does not hold it
    }

    std::vector<std::uint32_t> listThreads(std::uint32_t pid) override {
        std::vector<std::uint32_t> tids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) return tids;
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        if (Thread32First(snap, &entry)) {
            do {
                if (entry.th32OwnerProcessID == pid) tids.push_back(entry.th32ThreadID);
                entry.dwSize = sizeof(entry);
            } while (Thread32Next(snap, &entry));
        }
        CloseHandle(snap);
        return tids;
    }

    Result<std::vector<std::string>> listSessions(std::string_view prefix) override {
        return presentmon::listEtwSessions(prefix);
    }

private:
    struct Context {
        EtwRecordCallback callback;
    };
    struct UniqueToken {
        HANDLE h;
        ~UniqueToken() { if (h) CloseHandle(h); }
    };
    static VOID WINAPI onRecord(PEVENT_RECORD record) {
        auto* context = static_cast<Context*>(record->UserContext);
        if (!context || !context->callback) return;
        try {
            context->callback(*record);
        } catch (...) {
            // A callback must never unwind into ProcessTrace; the provider counts its own failures.
        }
    }

    std::mutex mutex_;
    std::vector<std::unique_ptr<Context>> contexts_;
};

}  // namespace

EtwCall etwCall(unsigned long win32) {
    EtwCall c;
    c.win32 = win32;
    if (win32 != 0) c.text = systemMessage(win32);
    return c;
}

std::unique_ptr<IEtwApi> makeRealEtwApi() { return std::make_unique<RealEtwApi>(); }

}  // namespace ludoris::capture::etw
