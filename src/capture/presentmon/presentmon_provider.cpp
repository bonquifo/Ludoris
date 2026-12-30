#include "presentmon_provider.h"

#include "../../platform/qpc.h"
#include "../../platform/text.h"
#include "../../storage/repositories.h"
#include "../capture_spool.h"
#include "presentmon_probe.h"

namespace ludoris::capture::presentmon {

PresentMonProvider::PresentMonProvider(PresentMonProviderOptions options) : options_(std::move(options)) {}

PresentMonProvider::~PresentMonProvider() { (void)stop(); }

nlohmann::json PresentMonProvider::versions() const {
    return {{"tool", "PresentMon"}, {"version", "2.6.1"}, {"binary", binaryPath_.empty() ? "unresolved" : "verified"}};
}

Status PresentMonProvider::start(const ProviderContext& ctx) {
    auto binary = resolvePresentMonBinary(options_.environment);
    if (!binary) return binary.error();
    binaryPath_ = pathToUtf8(binary.value());

    PresentMonConfig cfg;
    cfg.binaryPath = binary.value();
    cfg.sessionId = ctx.session;
    cfg.target = ctx.process;
    cfg.clock = *ctx.clock;
    cfg.sink = ctx.sink;
    cfg.recordLimitSeconds = ctx.recordLimitSeconds;
    cfg.trackPcLatency = ctx.trackPcLatency;
    cfg.trackHybridPresent = ctx.trackHybridPresent;
    cfg.gracefulStopTimeout = options_.gracefulStopTimeout;
    cfg.startupGrace = options_.startupGrace;
    cfg.verifyBinary = [env = options_.environment] { return verifyPresentMonBinary(env); };
    if (ctx.retainRaw) cfg.rawCsvPath = ctx.stagingDir / kRawCsvName;
    cfg.beforeStart = [this](const std::string& sessionName) -> Status {
        if (!options_.store) return Ok();
        auto g = options_.store->lock();
        auto op = storage::operations::begin(g.db(), "etw_session:" + sessionName, UtcMicros{utcNowMicros()});
        if (!op) return op.error();
        operation_ = op.value();
        return Ok();
    };

    session_ = std::make_unique<PresentMonSession>(std::move(cfg));
    if (auto s = session_->start(); !s) {
        finishOperation(false, s.error());
        return s;
    }
    stopMonitor_ = false;
    monitor_ = std::thread([this, ctx] { monitor(ctx); });
    return Ok();
}

void PresentMonProvider::finishOperation(bool ok, const std::optional<Error>& error) {
    if (!operation_ || !options_.store) return;
    auto g = options_.store->lock();
    (void)storage::operations::finish(g.db(), *operation_, ok, error, report_.detail, UtcMicros{utcNowMicros()});
    operation_.reset();
}

// PresentMon ending on its own (pipe break, helper crash, schema mismatch, rights revoked) is a provider failure.
void PresentMonProvider::monitor(ProviderContext ctx) {
    while (!stopMonitor_) {
        if (session_->state() == PresentMonState::Failed) {
            const auto err = session_->failure().value_or(
                makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The frame timing helper stopped unexpectedly."));
            if (ctx.onFailure) ctx.onFailure(err.code == ErrorCode::RightsDenied ? StopReason::RightsDenied : StopReason::ProviderFailure, err);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

ProviderStopReport PresentMonProvider::stop() {
    if (stopped_ || !session_) return report_;
    stopped_ = true;
    stopMonitor_ = true;
    if (monitor_.joinable()) monitor_.join();
    auto r = session_->stop(false);
    const auto stats = session_->stats();
    report_.stderrTail = stats.stderrTail;
    nlohmann::json detail = nlohmann::json::object();
    detail["stats"] = stats;
    detail["streams"] = session_->streams().toJson();
    detail["etwSession"] = session_->sessionName();
    if (r) {
        report_.forced = r.value().forced();
        detail["stop"] = {{"kind", toString(r.value().kind)},
                          {"shutdownLatencyMs", r.value().shutdownLatency.count()},
                          {"etwSessionLeftOver", r.value().etwSessionLeftOver},
                          {"note", r.value().note}};
        if (r.value().processExitLatency) detail["stop"]["processExitLatencyMs"] = r.value().processExitLatency->count();
        report_.released.push_back("PresentMon helper process and job released");
        report_.released.push_back(r.value().etwSessionLeftOver ? "ETW session " + session_->sessionName() + " STILL LISTED" : "ETW session " + session_->sessionName() + " stopped");
    } else {
        detail["stopError"] = r.error();
    }
    report_.detail = detail;
    finishOperation(r.ok() && !r.value().etwSessionLeftOver, r ? std::nullopt : std::optional<Error>(r.error()));
    return report_;
}

}  // namespace ludoris::capture::presentmon
