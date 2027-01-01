#include "performance_model.h"

#include <algorithm>
#include <cmath>

namespace ludoris::analysis {
namespace {

constexpr double kBinMs = 0.25;
constexpr std::size_t kBins = 400;               // below 100 ms
constexpr double kSlowestShare = 0.01;
constexpr double kSlowOverTypical = 1.5;

nlohmann::json optional(const std::optional<double>& v) { return v ? nlohmann::json(*v) : nlohmann::json(nullptr); }
std::optional<double> optional(const nlohmann::json& j) { return j.is_number() ? std::optional<double>(j.get<double>()) : std::nullopt; }

}  // namespace

const char* limitName(Limit limit) {
    switch (limit) {
        case Limit::Gpu: return "gpu";
        case Limit::Cpu: return "cpu";
        case Limit::Cap: return "cap";
        case Limit::None: break;
    }
    return "none";
}

PerformanceModel buildModel(const std::vector<WindowFeatures>& windows, const std::vector<Present>& rendered, std::int64_t presents,
                            std::optional<double> configuredCap, const RulesConfig& config) {
    PerformanceModel m;
    m.presents = presents;
    for (const auto& w : windows) {
        if (!w.evaluable || !w.renderedMedianMs) continue;
        Stretch s;
        s.seconds = w.seconds;
        s.frameMs = *w.renderedMedianMs;
        s.presentMs = w.medianMs;
        s.gpuMs = w.gpuBusyMs;
        s.cpuMs = w.cpuBusyMs;
        s.threadCores = w.busiestThreadCores;
        s.shownFps = w.shownFps;
        s.gpuClockMhz = w.graphicsClockMhz;
        s.gpuUtil = w.gpuUtilPercent;
        s.limit = limitOf(w, config);
        if (s.limit == Limit::Cap) s.capRate = configuredCap ? configuredCap : w.pacingRateFps;
        m.stretches.push_back(s);
    }

    m.histogram.assign(kBins, 0);
    std::vector<std::size_t> order;
    order.reserve(rendered.size());
    for (std::size_t i = 0; i < rendered.size(); ++i) {
        const double ms = rendered[i].ms;
        if (!(ms > 0)) continue;
        const auto bin = static_cast<std::size_t>(ms / kBinMs);
        if (bin < kBins) ++m.histogram[bin];
        else {
            ++m.overflowCount;
            m.overflowMs += ms;
        }
        ++m.frames;
        m.seconds += ms / 1000.0;
        order.push_back(i);
    }
    // The slowest frames: which part was busy for most of them. Only frames that are slow count: in an even run the
    // slowest 1 % are ordinary frames, and they would hide the few that are not.
    std::vector<double> lengths;
    lengths.reserve(order.size());
    for (const auto i : order) lengths.push_back(rendered[i].ms);
    double typical = 0;
    if (!lengths.empty()) {
        std::nth_element(lengths.begin(), lengths.begin() + static_cast<std::ptrdiff_t>(lengths.size() / 2), lengths.end());
        typical = lengths[lengths.size() / 2];
    }
    const auto slow = static_cast<std::size_t>(std::ceil(kSlowestShare * static_cast<double>(order.size())));
    if (slow > 0) {
        std::nth_element(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(slow - 1), order.end(),
                         [&](std::size_t a, std::size_t b) { return rendered[a].ms > rendered[b].ms; });
        for (std::size_t k = 0; k < slow; ++k) {
            const Present& p = rendered[order[k]];
            if (!p.gpu || !p.cpu || p.ms < kSlowOverTypical * typical) continue;
            ++m.slowFrames;
            if (*p.gpu >= config.gpuBusyRatioHigh * p.ms) ++m.slowGpu;
            else if (*p.cpu >= config.cpuBusyRatioHigh * p.ms) ++m.slowCpu;
        }
    }
    return m;
}

nlohmann::json toJson(const PerformanceModel& m) {
    nlohmann::json stretches = nlohmann::json::array();
    for (const auto& s : m.stretches)
        stretches.push_back({s.seconds, s.frameMs, s.presentMs, optional(s.gpuMs), optional(s.cpuMs), optional(s.threadCores),
                             optional(s.shownFps), optional(s.gpuClockMhz), optional(s.gpuUtil), static_cast<int>(s.limit),
                             optional(s.capRate)});
    return {{"version", kModelVersion},
            {"stretches", stretches},
            {"histogram", {{"bin_ms", kBinMs}, {"counts", m.histogram}, {"overflow_count", m.overflowCount}, {"overflow_ms", m.overflowMs}}},
            {"frames", m.frames},
            {"seconds", m.seconds},
            {"presents", m.presents},
            {"slowest", {{"frames", m.slowFrames}, {"gpu", m.slowGpu}, {"cpu", m.slowCpu}}}};
}

std::optional<PerformanceModel> modelFromJson(const nlohmann::json& j) {
    if (!j.is_object() || j.value("version", "") != kModelVersion) return std::nullopt;
    PerformanceModel m;
    try {
        for (const auto& row : j.at("stretches")) {
            Stretch s;
            s.seconds = row.at(0).get<double>();
            s.frameMs = row.at(1).get<double>();
            s.presentMs = row.at(2).get<double>();
            s.gpuMs = optional(row.at(3));
            s.cpuMs = optional(row.at(4));
            s.threadCores = optional(row.at(5));
            s.shownFps = optional(row.at(6));
            s.gpuClockMhz = optional(row.at(7));
            s.gpuUtil = optional(row.at(8));
            const int limit = row.at(9).get<int>();
            if (limit < 0 || limit > static_cast<int>(Limit::Cap)) return std::nullopt;
            s.limit = static_cast<Limit>(limit);
            s.capRate = optional(row.at(10));
            m.stretches.push_back(s);
        }
        const auto& h = j.at("histogram");
        m.histogram = h.at("counts").get<std::vector<std::int64_t>>();
        m.overflowCount = h.at("overflow_count").get<std::int64_t>();
        m.overflowMs = h.at("overflow_ms").get<double>();
        m.frames = j.at("frames").get<std::int64_t>();
        m.seconds = j.at("seconds").get<double>();
        m.presents = j.at("presents").get<std::int64_t>();
        const auto& slow = j.at("slowest");
        m.slowFrames = slow.at("frames").get<std::int64_t>();
        m.slowGpu = slow.at("gpu").get<std::int64_t>();
        m.slowCpu = slow.at("cpu").get<std::int64_t>();
    } catch (const nlohmann::json::exception&) {
        return std::nullopt;
    }
    return m;
}

}  // namespace ludoris::analysis
