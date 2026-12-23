#pragma once
// Reads a REA report while it arrives. A report can be hundreds of megabytes, so it is never held whole: the entries of
// the lists the caller asks for are handed over one at a time. Nothing is accepted from a report that is not about the
// files that were asked for.
#include "rea_runner.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <span>
#include <string_view>

namespace ludoris::inspection {

struct ReaReport {
    bool incomplete = false;          // REA says it could not read everything, or found no code; what it sent is a lower bound
    std::uint64_t outputBytes = 0;
    std::uint64_t peakMemoryBytes = 0;
};

// `section` is a list directly under normalized_result, such as "types"; entries arrive in the report's order. Entries
// handed over before an error are to be discarded with the rest.
using ReaEntryHandler = std::function<void(std::string_view section, const nlohmann::json& entry)>;

// Errors: those of IReaRunner::run; Unsupported (REA cannot read this kind of file); IntegrityError (the report is about
// other bytes, or Ludoris's copy of REA is damaged); ParseError; ProviderFailure.
Result<ReaReport> readReaReport(IReaRunner& runner, const ManagedRequest& request, std::span<const std::string_view> sections,
                                const ReaEntryHandler& handler, std::stop_token stop);
Result<ReaReport> readReaReport(IReaRunner& runner, const Il2cppRequest& request, std::span<const std::string_view> sections,
                                const ReaEntryHandler& handler, std::stop_token stop);

}  // namespace ludoris::inspection
