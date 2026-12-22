#pragma once
// B3.4: control of ETW sessions by NAME. Ludoris only ever stops sessions it named itself (Ludoris-PM-<sessionId>); it
// never starts a trace session of its own here and never touches a session it did not create.
#include "../../domain/result.h"

#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture::presentmon {

enum class EtwStopOutcome { Stopped, NotFound };

// ControlTraceW(0, name, props, EVENT_TRACE_CONTROL_STOP). NotFound is a normal outcome (nothing to stop).
// Errors: Denied (access denied), IoError.
Result<EtwStopOutcome> stopEtwSession(const std::string& sessionName);

// QueryAllTracesW: names of the running sessions whose name starts with `namePrefix` (case-insensitive; empty = all).
Result<std::vector<std::string>> listEtwSessions(std::string_view namePrefix = {});

// True when a session with exactly this name (case-insensitive) is running.
Result<bool> etwSessionExists(const std::string& sessionName);

}  // namespace ludoris::capture::presentmon
