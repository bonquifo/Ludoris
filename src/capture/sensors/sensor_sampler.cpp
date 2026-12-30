#include "sensor_sampler.h"

#include "../../domain/time.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <system_error>

namespace ludoris::capture {

namespace {

constexpr int kMinIntervalMs = 10;
constexpr int kMaxIntervalMs = 60'000;
constexpr std::size_t kMaxTickCostSamples = 200'000;

double ftToSeconds(const FILETIME& ft) {
    return static_cast<double>((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) * 1e-7;
}

// Nominal CPU frequency in MHz from the registry (read-only, no elevation); the thread cycle counter ticks at about this rate.
std::optional<double> nominalCpuMhz() {
    DWORD mhz = 0;
    DWORD size = sizeof(mhz);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &size) != ERROR_SUCCESS || mhz == 0)
        return std::nullopt;
    return static_cast<double>(mhz);
}

std::string statusText(MetricStatus s) { return nlohmann::json(s).get<std::string>(); }

}  // namespace

SensorSampler::SensorSampler(std::shared_ptr<ISensorSources> sources, SensorSamplerOptions options)
    : sources_(std::move(sources)), options_(options) {}

SensorSampler::~SensorSampler() {
    (void)stop();
}

nlohmann::json SensorSampler::versions() const {
    nlohmann::json j = nlohmann::json::object();
    j["provider"] = "sensors";
    j["interval_ms_option"] = options_.intervalMs;
    j["pcie_throughput_every_s"] = options_.pcieThroughputEveryS;
    j["pdh_fast_expand_seconds"] = options_.pdhFastExpandSeconds;
    j["pdh_reexpand_seconds"] = options_.pdhReexpandSeconds;
    j["attribution_min_consecutive_active_ticks"] = options_.attribution.minConsecutiveActiveTicks;
    j["attribution_reevaluate_every_ticks"] = options_.attribution.reevaluateEveryTicks;
    return j;
}

Status SensorSampler::start(const ProviderContext& ctx) {
    std::scoped_lock lock(mu_);
    if (running_) return makeError(ErrorCode::InvalidState, Subsystem::Capture, "The sensor sampler is already running.");
    if (!sources_) return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "The sensor sampler has no sources.");
    if (!ctx.sink || !ctx.clock)
        return makeError(ErrorCode::InvalidArgument, Subsystem::Capture, "The sensor sampler needs a clock and a sink.");

    ctx_ = ctx;
    int intervalMs = options_.intervalMs > 0 ? options_.intervalMs : (ctx.sampleIntervalMs > 0 ? ctx.sampleIntervalMs : 1000);
    intervalMs = std::clamp(intervalMs, kMinIntervalMs, kMaxIntervalMs);
    intervalNs_ = static_cast<std::int64_t>(intervalMs) * 1'000'000;

    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!stopEvent_)
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The sensor sampler could not create its stop event.",
                         "CreateEvent failed with Windows error " + std::to_string(GetLastError()));
    timer_.reset(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    if (!timer_) {
        const DWORD err = GetLastError();
        stopEvent_.reset();
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The sensor sampler could not create its high-resolution timer.",
                         "CreateWaitableTimerEx(HIGH_RESOLUTION) failed with Windows error " + std::to_string(err));
    }

    SensorEngineConfig cfg;
    cfg.session = ctx.session;
    cfg.pid = ctx.process.pid;
    cfg.adapterKey = ctx.adapterKey;
    cfg.pcieThroughputEveryNs = static_cast<std::int64_t>(std::max(0, options_.pcieThroughputEveryS)) * kNanosPerSecond;
    cfg.pdhFastExpandNs = static_cast<std::int64_t>(std::max(0, options_.pdhFastExpandSeconds)) * kNanosPerSecond;
    cfg.pdhReexpandNs = static_cast<std::int64_t>(std::max(1, options_.pdhReexpandSeconds)) * kNanosPerSecond;
    cfg.attribution = options_.attribution;
    cfg.sampleThreads = options_.sampleThreads && options_.threadSkipReason.empty();
    engine_ = std::make_unique<SensorTickEngine>(
        *sources_, std::move(cfg), [this](SensorSample&& s) { deliver(std::move(s)); },
        [this](const std::string& status, const nlohmann::json& evidence) {
            if (ctx_.onAttribution) ctx_.onAttribution(status, evidence);
        });
    engine_->setFactSink([this](const std::string& kind, ElapsedNs at, nlohmann::json value) {
        ctx_.sink->onEvent(factEvent(kind, at, std::move(value)));
    });
    if (!options_.sampleThreads)
        ctx_.sink->onEvent(factEvent("thread_sampling", ElapsedNs{0}, {{"status", "skipped"}, {"reason", "turned off in Preferences"}}));
    else if (!options_.threadSkipReason.empty())
        ctx_.sink->onEvent(factEvent("thread_sampling", ElapsedNs{0}, {{"status", "skipped"}, {"reason", options_.threadSkipReason}}));

    stats_ = Stats{};
    threadCpuSeconds_ = 0;
    cpuAfterOpenSeconds_ = 0;
    steadyWallSeconds_ = 0;
    openMs_ = 0;
    cyclesAfterOpen_ = 0;
    cyclesTotal_ = 0;
    stopRequested_ = false;
    startQpc_ = ctx.clock->nowQpc();
    try {
        thread_ = std::thread([this] { run(); });
    } catch (const std::system_error& e) {
        engine_.reset();
        timer_.reset();
        stopEvent_.reset();
        return makeError(ErrorCode::ProviderFailure, Subsystem::Capture, "The sensor sampler thread could not be started.", e.what());
    }
    running_ = true;
    return Ok();
}

void SensorSampler::deliver(SensorSample&& s) {
    ++stats_.samples;
    ++stats_.byStatus[statusText(s.status)];
    ctx_.sink->onSensor(std::move(s));
}

void SensorSampler::run() {
    SetThreadDescription(GetCurrentThread(), L"ludoris-sensors");
    const SessionClock& clock = *ctx_.clock;
    FILETIME created, exited, kernel, user;
    const std::int64_t freq = clock.metadata().qpcFrequency;
    const auto ticksFromNs = [&](std::int64_t ns) { return mulDivU64(static_cast<std::uint64_t>(ns), static_cast<std::uint64_t>(freq), 1'000'000'000ULL).value_or(0); };
    const std::int64_t intervalTicks = std::max<std::int64_t>(1, static_cast<std::int64_t>(ticksFromNs(intervalNs_)));

    SensorTarget target;
    target.pid = ctx_.process.pid;
    target.processHandle = ctx_.processHandle;
    target.adapterKey = ctx_.adapterKey;
    const std::int64_t openStart = clock.nowQpc();
    engine_->begin(sources_->open(target));
    openMs_ = static_cast<double>(clock.nowQpc() - openStart) * 1000.0 / static_cast<double>(freq);
    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) cpuAfterOpenSeconds_ = ftToSeconds(kernel) + ftToSeconds(user);
    steadyStartQpc_ = clock.nowQpc();
    ULONG64 cycles = 0;
    if (QueryThreadCycleTime(GetCurrentThread(), &cycles)) cyclesAfterOpen_ = cycles;

    std::int64_t deadline = clock.nowQpc();   // the first tick runs immediately and only primes the deltas
    for (;;) {
        if (WaitForSingleObject(stopEvent_.get(), 0) == WAIT_OBJECT_0) break;
        const std::int64_t before = clock.nowQpc();
        if (const auto elapsed = clock.toElapsed(before); elapsed.ok()) {
            engine_->tick(elapsed.value());
            ++stats_.ticks;
        } else {
            ++stats_.missedTicks;   // an unrepresentable timestamp: skip the tick rather than emit a wrong interval
        }
        const std::int64_t after = clock.nowQpc();
        const double tickWallMs = static_cast<double>(after - before) * 1000.0 / static_cast<double>(freq);
        stats_.tickTotalMs += tickWallMs;
        if (stats_.tickMs.size() < kMaxTickCostSamples) stats_.tickMs.push_back(tickWallMs);

        deadline += intervalTicks;
        if (after >= deadline) {   // the tick overran: count the deadlines that passed and re-anchor to the next future one
            const std::int64_t skipped = (after - deadline) / intervalTicks + 1;
            stats_.missedTicks += skipped;
            deadline += skipped * intervalTicks;
        }
        // Wait for the absolute deadline (QPC based, so there is no drift) or the stop event; never spin.
        bool stop = false;
        for (;;) {
            const std::int64_t remaining = deadline - clock.nowQpc();
            if (remaining <= 0) break;
            LARGE_INTEGER due;
            due.QuadPart = -std::max<std::int64_t>(1, static_cast<std::int64_t>(mulDivU64(static_cast<std::uint64_t>(remaining), 10'000'000ULL,
                                                                                         static_cast<std::uint64_t>(freq)).value_or(1)));
            if (!SetWaitableTimer(timer_.get(), &due, 0, nullptr, nullptr, FALSE)) {
                // The timer cannot be armed: wait on the stop event alone for the remaining time (still no spinning).
                const DWORD ms = static_cast<DWORD>(std::max<std::int64_t>(1, remaining * 1000 / freq));
                stop = WaitForSingleObject(stopEvent_.get(), ms) == WAIT_OBJECT_0;
                break;
            }
            const HANDLE handles[2] = {stopEvent_.get(), timer_.get()};
            const DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) {
                stop = true;
                break;
            }
        }
        if (stop) break;
    }

    if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) threadCpuSeconds_ = ftToSeconds(kernel) + ftToSeconds(user);
    ULONG64 cyclesEnd = 0;
    if (QueryThreadCycleTime(GetCurrentThread(), &cyclesEnd)) cyclesTotal_ = cyclesEnd;
    steadyWallSeconds_ = static_cast<double>(clock.nowQpc() - steadyStartQpc_) / static_cast<double>(freq);
    sources_->close();
}

ProviderStopReport SensorSampler::stop() {
    std::scoped_lock lock(mu_);
    ProviderStopReport report;
    if (!running_) {
        report.detail["running"] = false;
        return report;
    }
    stopRequested_ = true;
    SetEvent(stopEvent_.get());
    if (thread_.joinable()) thread_.join();
    running_ = false;

    const ElapsedNs now = ctx_.clock->nowElapsed().valueOr(ElapsedNs{0});
    const AttributionUpdate finalAttribution = engine_->finishAttribution(now);
    engine_->finishThreads(now);
    // The final evaluation is always delivered, even when the status did not change, so the stored evidence covers the whole run.
    if (ctx_.onAttribution) ctx_.onAttribution(std::string(toString(finalAttribution.status)), finalAttribution.evidence);

    const std::int64_t freq = ctx_.clock->metadata().qpcFrequency;
    const double wallSeconds = static_cast<double>(ctx_.clock->nowQpc() - startQpc_) / static_cast<double>(freq);
    std::vector<double> costs = stats_.tickMs;
    std::sort(costs.begin(), costs.end());
    const auto pct = [&](double p) { return costs.empty() ? 0.0 : costs[std::min(costs.size() - 1, static_cast<std::size_t>(p * static_cast<double>(costs.size())))]; };

    nlohmann::json d = nlohmann::json::object();
    d["running"] = true;
    d["interval_ms"] = intervalNs_ / 1'000'000;
    d["ticks"] = stats_.ticks;
    d["missed_ticks"] = stats_.missedTicks;
    d["samples_total"] = stats_.samples;
    d["samples_by_status"] = stats_.byStatus;
    d["max_sampling_duration_ms"] = costs.empty() ? 0.0 : costs.back();
    d["median_sampling_duration_ms"] = pct(0.5);
    d["p95_sampling_duration_ms"] = pct(0.95);
    d["total_sampling_duration_ms"] = stats_.tickTotalMs;
    d["open_ms"] = openMs_;
    d["sampler_thread_cpu_seconds"] = threadCpuSeconds_;
    d["sampler_thread_cpu_percent_of_one_core"] = wallSeconds > 0 ? threadCpuSeconds_ * 100.0 / wallSeconds : 0.0;
    // After the one-time open() (adapter lookup, disk mapping, PDH setup), which is not a per-second cost.
    const double steadyCpu = std::max(0.0, threadCpuSeconds_ - cpuAfterOpenSeconds_);
    d["steady_state_cpu_seconds"] = steadyCpu;
    d["steady_state_cpu_percent_of_one_core"] = steadyWallSeconds_ > 0 ? steadyCpu * 100.0 / steadyWallSeconds_ : 0.0;
    // GetThreadTimes is quantized to the 15.6 ms scheduler tick, which is coarse for a thread that works about 1 ms per second;
    // the cycle counter gives a finer (approximate, TSC-rate) figure.
    d["steady_state_cycles"] = cyclesTotal_ >= cyclesAfterOpen_ ? nlohmann::json(cyclesTotal_ - cyclesAfterOpen_) : nlohmann::json(nullptr);
    if (const auto mhz = nominalCpuMhz(); mhz && steadyWallSeconds_ > 0 && cyclesTotal_ >= cyclesAfterOpen_)
        d["steady_state_cpu_percent_by_cycles"] = static_cast<double>(cyclesTotal_ - cyclesAfterOpen_) / (*mhz * 1e6) / steadyWallSeconds_ * 100.0;
    else
        d["steady_state_cpu_percent_by_cycles"] = nullptr;
    std::vector<double> pdhMs = engine_->pdhReadMs();
    std::sort(pdhMs.begin(), pdhMs.end());
    d["pdh_read_median_ms"] = pdhMs.empty() ? 0.0 : pdhMs[pdhMs.size() / 2];
    d["pdh_read_max_ms"] = pdhMs.empty() ? 0.0 : pdhMs.back();
    d["pdh_wildcard_expansions"] = engine_->pdhExpansionsRequested();
    d["attribution"] = nlohmann::json{{"status", std::string(toString(finalAttribution.status))}, {"evidence", finalAttribution.evidence}};
    d["sources"] = sources_->describe();
    report.detail = std::move(d);
    report.released = {"sensor sampler thread joined", "high-resolution waitable timer closed", "stop event closed",
                       "PDH queries and counters closed"};

    timer_.reset();
    stopEvent_.reset();
    engine_.reset();
    return report;
}

}  // namespace ludoris::capture
