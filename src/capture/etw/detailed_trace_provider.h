#pragma once
// B3.9: the opt-in detailed ETW trace (session kind `detailed`) as a capture provider.
//
// Tier model (MASTER_PLAN 3.4c): Tier U = manifest providers in an ordinary real-time session `Ludoris-Detail-<id>`;
// Tier K = kernel flags in a system-logger session `Ludoris-Kernel-<id>` (needs an elevated token); Tier P = Tier K plus
// PROFILE sampling (needs an elevated token holding SeSystemProfilePrivilege). The token decides which tiers are attempted;
// every call's exact Win32 error is recorded per tier; a denied tier is never retried. Ludoris never elevates, prompts, joins
// groups or installs anything. Events are decoded with TDH, filtered to the target process the moment they arrive and
// aggregated into 10 ms bins; raw events are not retained. Results are sensor samples with source "etw", and at the end
// facts about libraries, samples, memory, threads and files (detail_collector.h).
#include "../../platform/process_token.h"
#include "../providers.h"
#include "etw_aggregator.h"
#include "etw_api.h"

#include <chrono>
#include <memory>
#include <optional>
#include <vector>

namespace ludoris::capture::etw {

struct DetailedTraceOptions {
    // The user accepted the "ETW is system-wide, events are filtered in memory to the target, nothing unrelated is
    // persisted" disclosure (CaptureScopes::acceptedSystemTraceDisclosure). start() refuses when false.
    bool disclosureAccepted = false;
    std::chrono::milliseconds maxDuration{120'000};      // the trace stops itself after this long; the capture goes on
    std::int64_t binNs = 10'000'000;                     // 10 ms bins
    std::size_t maxThreadRows = 64;                      // per-thread rows are capped to the top N threads (see aggregator)
    std::size_t maxTotalRows = 400'000;                  // hard budget of sensor rows for the whole trace
    std::chrono::milliseconds flushInterval{250};
    // ETW buffers are flushed about once per second; bins are finalized this long behind the wall clock.
    std::chrono::milliseconds deliveryAllowance{2000};
    std::chrono::milliseconds consumerJoinTimeout{10000};
    // Logical processor -> group of cores sharing one level-3 cache; empty = asked from Windows at start.
    std::vector<int> cpuGroups;
    std::int64_t responseTimeTickNs = 100;               // unit of the disk HighResResponseTime field
    // Token facts; empty = queryTokenFacts() at start. Tests inject facts.
    std::optional<TokenFacts> token;
    // Validation only: attempt Tier K/P even when the token says they cannot work, to record the exact Win32 error.
    bool attemptKernelTiersRegardlessOfToken = false;
    // The Win32 ETW surface; null = the real one.
    std::shared_ptr<IEtwApi> api;
};

struct TierPlan {
    bool tierU = true;
    bool tierK = false;
    bool tierP = false;
    std::string kNote;     // why a tier is not attempted
    std::string pNote;
};
// Tier U is always attempted; K only for an elevated token; P only for an elevated token that holds SeSystemProfilePrivilege.
TierPlan planTiers(const TokenFacts& token, bool attemptKernelTiersRegardlessOfToken);

// MetricStatus recorded for a tier that failed with this Win32 error: access denied / privilege not held -> Denied,
// "not supported / not found" class -> Unsupported, anything else -> NotCollected.
MetricStatus metricStatusForWin32(unsigned long win32);

std::string detailSessionName(const SessionId& id);   // Ludoris-Detail-<id>
std::string kernelSessionName(const SessionId& id);   // Ludoris-Kernel-<id>

class DetailedTraceProvider final : public ICaptureProvider {
public:
    explicit DetailedTraceProvider(DetailedTraceOptions options);
    ~DetailedTraceProvider() override;
    DetailedTraceProvider(const DetailedTraceProvider&) = delete;
    DetailedTraceProvider& operator=(const DetailedTraceProvider&) = delete;

    std::string name() const override { return "detailed_etw"; }
    nlohmann::json versions() const override;
    // Ok when at least one tier works. Otherwise rights_denied (ERROR_ACCESS_DENIED), unsupported or provider_failure, with
    // the per-tier outcomes in the error's technical detail (JSON).
    Status start(const ProviderContext& ctx) override;
    ProviderStopReport stop() override;

    // Per-tier outcomes recorded so far (attempted, started, every Win32 call with its code and text).
    nlohmann::json tiers() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ludoris::capture::etw
