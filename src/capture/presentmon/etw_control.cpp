#include "etw_control.h"

#include "../../platform/text.h"

#include <windows.h>
#include <evntrace.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace ludoris::capture::presentmon {

namespace {

constexpr std::size_t kNameChars = 1024;

// EVENT_TRACE_PROPERTIES followed by room for the logger name and log file name, as ControlTrace requires.
struct PropertiesBuffer {
    std::vector<unsigned char> bytes;
    PropertiesBuffer() : bytes(sizeof(EVENT_TRACE_PROPERTIES) + 2 * kNameChars * sizeof(wchar_t), 0) { reset(); }
    void reset() {
        std::fill(bytes.begin(), bytes.end(), static_cast<unsigned char>(0));
        auto* p = props();
        p->Wnode.BufferSize = static_cast<ULONG>(bytes.size());
        p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        p->LogFileNameOffset = static_cast<ULONG>(sizeof(EVENT_TRACE_PROPERTIES) + kNameChars * sizeof(wchar_t));
    }
    EVENT_TRACE_PROPERTIES* props() { return reinterpret_cast<EVENT_TRACE_PROPERTIES*>(bytes.data()); }
    std::wstring loggerName() {
        const auto* p = props();
        if (p->LoggerNameOffset == 0 || p->LoggerNameOffset >= bytes.size()) return {};
        const auto* name = reinterpret_cast<const wchar_t*>(bytes.data() + p->LoggerNameOffset);
        std::size_t n = 0;
        while (n < kNameChars && name[n] != L'\0') ++n;
        return std::wstring(name, n);
    }
};

std::wstring lowerW(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

}  // namespace

Result<EtwStopOutcome> stopEtwSession(const std::string& sessionName) {
    PropertiesBuffer buffer;
    const std::wstring name = fromUtf8(sessionName);
    const ULONG rc = ControlTraceW(0, name.c_str(), buffer.props(), EVENT_TRACE_CONTROL_STOP);
    if (rc == ERROR_SUCCESS) return EtwStopOutcome::Stopped;
    if (rc == ERROR_WMI_INSTANCE_NOT_FOUND) return EtwStopOutcome::NotFound;
    if (rc == ERROR_ACCESS_DENIED)
        return makeError(ErrorCode::Denied, Subsystem::Capture, "Access was denied while stopping the trace session.", sessionName + ": ControlTraceW returned 5");
    return makeError(ErrorCode::IoError, Subsystem::Capture, "The trace session could not be stopped.",
                     sessionName + ": ControlTraceW returned " + std::to_string(rc));
}

Result<std::vector<std::string>> listEtwSessions(std::string_view namePrefix) {
    constexpr ULONG kMaxSessions = 64;
    std::vector<PropertiesBuffer> buffers(kMaxSessions);
    EVENT_TRACE_PROPERTIES* pointers[kMaxSessions];
    for (ULONG i = 0; i < kMaxSessions; ++i) pointers[i] = buffers[i].props();
    ULONG count = 0;
    const ULONG rc = QueryAllTracesW(pointers, kMaxSessions, &count);
    if (rc == ERROR_ACCESS_DENIED)
        return makeError(ErrorCode::Denied, Subsystem::Capture, "Listing trace sessions was denied.", "QueryAllTracesW returned 5");
    if (rc != ERROR_SUCCESS && rc != ERROR_MORE_DATA)
        return makeError(ErrorCode::IoError, Subsystem::Capture, "The trace sessions could not be listed.", "QueryAllTracesW returned " + std::to_string(rc));
    const std::wstring prefix = lowerW(fromUtf8(namePrefix));
    std::vector<std::string> names;
    for (ULONG i = 0; i < count && i < kMaxSessions; ++i) {
        const std::wstring name = buffers[i].loggerName();
        if (name.empty()) continue;
        if (lowerW(name).compare(0, prefix.size(), prefix) == 0) names.push_back(toUtf8(name));
    }
    return names;
}

Result<bool> etwSessionExists(const std::string& sessionName) {
    auto names = listEtwSessions(sessionName);
    if (!names) return names.error();
    const std::wstring want = lowerW(fromUtf8(sessionName));
    for (const auto& n : names.value())
        if (lowerW(fromUtf8(n)) == want) return true;
    return false;
}

}  // namespace ludoris::capture::presentmon
