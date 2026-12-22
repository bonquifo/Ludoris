#pragma once
#include <stop_token>

namespace ludoris {

// Routes Ctrl+C / Ctrl+Break / console close to stop_source.request_stop(). The handler only requests a stop;
// the owner of the work performs an orderly cleanup. The source must outlive the process's main loop.
void installConsoleStopHandler(std::stop_source& source);

}  // namespace ludoris
