#pragma once
// B3.9: the thin Win32 ETW surface the detailed-trace provider uses, behind an interface so partial failures, stop order
// and session cleanup can be tested without ETW rights (a scripted implementation lives in tests\). Every call reports the
// exact Win32 error code and its system message; nothing here retries, elevates or changes the token's groups.
#include "../../domain/result.h"

#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture::etw {

struct EtwCall {
    unsigned long win32 = 0;
    std::string text;          // FormatMessage text of `win32` (UTF-8, no trailing newline); empty on success
    bool ok() const { return win32 == 0; }
};
// Builds an EtwCall from an error code (looks up the system message).
EtwCall etwCall(unsigned long win32);

struct EtwSessionSpec {
    std::string name;                  // always "Ludoris-Detail-<id>" or "Ludoris-Kernel-<id>"
    bool systemLogger = false;         // EVENT_TRACE_SYSTEM_LOGGER_MODE (Tier K)
    GUID sessionGuid{};
    unsigned long bufferKb = 64;
    unsigned long maxBuffers = 128;
    unsigned long flushSeconds = 1;
};

struct EtwProviderEnable {
    GUID provider{};
    std::string label;                 // e.g. "Microsoft-Windows-Kernel-File"
    std::uint64_t matchAnyKeyword = 0;
    std::uint8_t level = 4;
    std::vector<std::uint32_t> pidFilter;   // EVENT_FILTER_TYPE_PID; empty = no filter
};

struct EtwSessionStats {
    unsigned long eventsLost = 0;
    unsigned long buffersLost = 0;
    unsigned long realTimeBuffersLost = 0;
    unsigned long buffersWritten = 0;
    unsigned long numberOfBuffers = 0;
    unsigned long freeBuffers = 0;
};

using EtwRecordCallback = std::function<void(const EVENT_RECORD&)>;

class IEtwApi {
public:
    virtual ~IEtwApi() = default;
    // StartTraceW. On success `handle` is the session handle.
    virtual EtwCall startSession(const EtwSessionSpec& spec, TRACEHANDLE& handle) = 0;
    // TraceSetInformation(TraceSystemTraceEnableFlagsInfo): the kernel group masks (element 0 = EVENT_TRACE_FLAG_* flags).
    virtual EtwCall setSystemFlags(TRACEHANDLE handle, const std::array<unsigned long, 8>& masks) = 0;
    // EnableTraceEx2(EVENT_CONTROL_CODE_ENABLE_PROVIDER).
    virtual EtwCall enableProvider(TRACEHANDLE handle, const EtwProviderEnable& enable) = 0;
    // ControlTraceW(QUERY) by session name.
    virtual EtwCall querySession(const std::string& name, EtwSessionStats& stats) = 0;
    // ControlTraceW(STOP) by session name. ERROR_WMI_INSTANCE_NOT_FOUND (4201) means "not running" and is returned as-is.
    virtual EtwCall stopSession(const std::string& name) = 0;
    // OpenTraceW with PROCESS_TRACE_MODE_REAL_TIME | EVENT_RECORD | RAW_TIMESTAMP. `callback` runs on the ProcessTrace thread.
    virtual EtwCall openTrace(const std::string& name, EtwRecordCallback callback, TRACEHANDLE& traceHandle) = 0;
    // ProcessTrace: blocks until the session is stopped or the trace is closed. Returns the Win32 error code.
    virtual unsigned long processTrace(TRACEHANDLE traceHandle) = 0;
    // CloseTrace (ERROR_CTX_CLOSE_PENDING counts as success).
    virtual EtwCall closeTrace(TRACEHANDLE traceHandle) = 0;
    // Enables SeSystemProfilePrivilege in our own token when the token already holds it. ERROR_NOT_ALL_ASSIGNED (1300)
    // when it does not. Never adds a privilege.
    virtual EtwCall enableSystemProfilePrivilege() = 0;
    // Thread ids of one process (Toolhelp snapshot, our own target only).
    virtual std::vector<std::uint32_t> listThreads(std::uint32_t pid) = 0;
    // Running trace sessions whose name starts with `prefix` (used to verify cleanup).
    virtual Result<std::vector<std::string>> listSessions(std::string_view prefix) = 0;
};

std::unique_ptr<IEtwApi> makeRealEtwApi();

}  // namespace ludoris::capture::etw
