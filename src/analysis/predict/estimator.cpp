#include "estimator.h"

#include "../analysis_version.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace ludoris::analysis::predict {

namespace {

using Runs = std::vector<const RunDescriptor*>;
using Metric = std::optional<double> RunMetrics::*;
constexpr Metric kAvg = &RunMetrics::avgFps;
constexpr Metric kLow = &RunMetrics::onePercentLowFps;

std::string join(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& i : items) out += (out.empty() ? "" : ", ") + i;
    return out;
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    const std::size_t n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

// Nearest rank on a sorted copy.
double percentile(std::vector<double> v, int p) {
    std::sort(v.begin(), v.end());
    const std::size_t rank = (static_cast<std::size_t>(p) * v.size() + 99) / 100;
    return v[rank == 0 ? 0 : rank - 1];
}

// The components a player can change. Fields inside one component change together (another GPU also has other VRAM).
struct Component {
    const char* name;
    std::vector<const char*> fields;
    bool scalable;
};
const std::vector<Component>& components() {
    static const std::vector<Component> list = {
        {"gpu", {field::kGpu, field::kGpuVram}, true},
        {"cpu", {field::kCpu}, true},
        {"memory", {field::kRamCapacity, field::kRamSpeed, field::kRamModules}, true},
        {"storage", {field::kStorageClass, field::kStorageLink}, true},
        {"form factor", {field::kFormFactor}, false},
        {"resolution", {field::kResolution}, true},
        {"render scale", {field::kRenderScale}, true},
        {"quality preset", {field::kQualityPreset}, true},
        {"upscaler", {field::kUpscaler}, true},
        {"frame generation", {field::kFrameGeneration}, true},
        {"ray tracing", {field::kRayTracing}, true},
        {"game build", {field::kBuild}, false},
        {"route", {field::kRoute}, false},
        {"frame cap", {field::kFrameCap}, false},
        {"vsync", {field::kVsync}, false},
        {"warmup protocol", {field::kWarmup}, false},
        {"collector", {field::kCollector}, false},
    };
    return list;
}

std::optional<std::string> lookup(const FieldMap& m, const std::string& k) {
    const auto it = m.find(k);
    return it == m.end() ? std::nullopt : std::optional<std::string>(it->second);
}

// Why a finished run cannot serve as evidence; empty when it can.
std::string unfit(const RunDescriptor& r, FrameDomain domain, const PredictConfig& c) {
    if (r.completeness == "partial") return "the recording is partial (it lost data or was cut short)";
    const auto it = r.metrics.find(domain);
    if (it == r.metrics.end()) return "no frame timing in the compared domain";
    const RunMetrics& m = it->second;
    if (!m.avgFps || *m.avgFps <= 0) return "no average frame rate";
    if (m.eligibleFrames < c.minEligibleFrames) return "too few frames";
    if (!m.activeSeconds || *m.activeSeconds < c.minActiveSeconds) return "shorter than the minimum duration";
    if (m.coverage && *m.coverage < c.minCoverage) return "large gaps in the frame timing";
    if (r.lossShare && *r.lossShare > c.maxLossShare) return "too many frames lost";
    return {};
}

std::vector<double> values(const Runs& runs, FrameDomain d, Metric metric) {
    std::vector<double> out;
    for (const auto* r : runs)
        if (const auto v = r->metrics.at(d).*metric) out.push_back(*v);
    return out;
}

nlohmann::json verdict(const std::optional<double>& target, double low, double high) {
    if (!target) return nullptr;
    if (low >= *target) return "meets_historically";
    if (high < *target) return "below_target";
    return "uncertain";
}

// Methods 1 and 2 for one metric.
nlohmann::json observedBlock(const Runs& runs, FrameDomain d, Metric metric, const std::optional<double>& target,
                             const PredictConfig& c) {
    const auto v = values(runs, d, metric);
    if (v.empty()) return nullptr;
    nlohmann::json points = nlohmann::json::array();
    for (const auto* r : runs)
        if (const auto x = r->metrics.at(d).*metric)
            points.push_back({{"sessionId", r->sessionId}, {"fps", *x}, {"origin", r->imported ? "imported" : "local"}, {"startUtc", r->startUtc}});
    nlohmann::json out = {{"points", points}, {"n", v.size()}, {"low", nullptr}, {"median", nullptr}, {"high", nullptr},
                          {"p10", nullptr}, {"p90", nullptr}, {"meetsTarget", target ? nlohmann::json("uncertain") : nlohmann::json(nullptr)}};
    if (static_cast<int>(v.size()) >= c.minRunsForRange) {
        const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
        out["low"] = *lo;
        out["median"] = median(v);
        out["high"] = *hi;
        out["meetsTarget"] = verdict(target, *lo, *hi);
        if (static_cast<int>(v.size()) >= c.minRunsForPercentiles) {
            out["p10"] = percentile(v, 10);
            out["p90"] = percentile(v, 90);
        }
    }
    return out;
}

struct Pair {
    const RunDescriptor* a;
    const RunDescriptor* b;
};

struct Scaling {
    bool usable = false;                     // the average-FPS estimate passed validation
    std::vector<std::string> reasons;        // why not
    std::vector<std::string> missing;        // what to record
    std::vector<std::string> caveats;
    nlohmann::json avg = nullptr, low = nullptr;
    nlohmann::json transition = nullptr;
    std::vector<std::pair<std::string, std::string>> sources;   // (session, role)
};

// Method 3 for one metric. Returns a null estimate with a reason when validation fails.
nlohmann::json scaleMetric(const Runs& baseline, const std::vector<Pair>& train, const std::vector<Pair>& holdout, FrameDomain d,
                           Metric metric, const std::optional<double>& target, const PredictConfig& c, std::string& why) {
    const auto base = values(baseline, d, metric);
    std::vector<double> ratios;
    for (const auto& p : train) {
        const auto a = p.a->metrics.at(d).*metric, b = p.b->metrics.at(d).*metric;
        if (a && b && *a > 0 && *b > 0) ratios.push_back(*b / *a);
    }
    if (static_cast<int>(base.size()) < c.minBaselineRuns || static_cast<int>(ratios.size()) < c.minTrainingPairs) {
        why = "not enough runs report this value";
        return nullptr;
    }
    const double kMed = median(ratios);
    const auto [kLo, kHi] = std::minmax_element(ratios.begin(), ratios.end());
    std::vector<double> errors, residuals;
    int covered = 0;
    nlohmann::json checks = nlohmann::json::array();
    for (const auto& p : holdout) {
        const auto a = p.a->metrics.at(d).*metric, b = p.b->metrics.at(d).*metric;
        if (!a || !b || *a <= 0 || *b <= 0) continue;
        const double predicted = *a * kMed;
        const double error = std::fabs(predicted - *b) / *b;
        errors.push_back(error);
        residuals.push_back((*b - predicted) / predicted);
        if (*b >= *a * *kLo && *b <= *a * *kHi) ++covered;
        checks.push_back({{"baselineSession", p.a->sessionId}, {"candidateSession", p.b->sessionId}, {"predicted", predicted},
                          {"observed", *b}, {"relativeError", error}});
    }
    if (static_cast<int>(errors.size()) < c.minHoldoutPairs) {
        why = "no held-out pair reports this value";
        return nullptr;
    }
    const double medianError = median(errors), worst = *std::max_element(errors.begin(), errors.end());
    if (medianError > c.maxMedianHoldoutError || worst > c.maxHoldoutError) {
        why = "validation failed: the held-out runs differ from the prediction by up to " +
              std::to_string(static_cast<int>(std::lround(worst * 100))) + " %";
        return nullptr;
    }
    const auto [bLo, bHi] = std::minmax_element(base.begin(), base.end());
    const double preLow = *bLo * *kLo, preHigh = *bHi * *kHi;
    const double low = preLow * std::max(0.0, 1.0 - worst), high = preHigh * (1.0 + worst);
    return {{"low", low},
            {"median", median(base) * kMed},
            {"high", high},
            {"beforeWidening", {{"low", preLow}, {"high", preHigh}}},
            {"ratios", {{"median", kMed}, {"min", *kLo}, {"max", *kHi}, {"n", ratios.size()}}},
            {"holdout", {{"n", errors.size()}, {"medianError", medianError}, {"worstError", worst}, {"residuals", residuals},
                         {"insideTrainingRange", covered}, {"checks", checks}}},
            {"meetsTarget", verdict(target, low, high)}};
}

Scaling tryScaling(const EstimateRequest& req, const std::vector<RunDescriptor>& runs, const Runs& fit, FrameDomain d,
                   const PredictConfig& c) {
    Scaling out;
    if (!req.baselineSessionId) {
        out.missing.push_back("Name a baseline session (baselineSession): a local run of today's setup under these conditions.");
        out.reasons.push_back("no baseline session");
        return out;
    }
    const auto found = std::find_if(runs.begin(), runs.end(), [&](const RunDescriptor& r) { return r.sessionId == *req.baselineSessionId; });
    if (found == runs.end() || found->imported || !unfit(*found, d, c).empty()) {
        out.reasons.push_back("the baseline session is not a usable local run of this game");
        out.missing.push_back("Record a new local run of today's setup and use it as the baseline.");
        return out;
    }
    const RunDescriptor& base = *found;

    // Which components change between the baseline and the target.
    std::vector<const Component*> changed;
    std::vector<std::string> unknown;
    for (const auto& comp : components()) {
        bool differs = false;
        for (const char* f : comp.fields) {
            const auto a = lookup(base.fields, f), b = lookup(req.target, f);
            if (a && b) differs = differs || *a != *b;
            else if (fieldRequired(f)) unknown.push_back(f);
        }
        if (differs) changed.push_back(&comp);
    }
    if (!unknown.empty()) {
        out.reasons.push_back("unknown conditions: " + join(unknown));
        out.missing.push_back("State these for the baseline run and the target: " + join(unknown) + ".");
        return out;
    }
    if (changed.empty()) {
        out.reasons.push_back("the target is the baseline configuration; there is nothing to scale");
        return out;
    }
    if (changed.size() > 1) {
        std::vector<std::string> names;
        for (const auto* comp : changed) names.push_back(comp->name);
        out.reasons.push_back("more than one thing changes (" + join(names) + "); separate effects are never combined");
        out.missing.push_back("Change one component at a time, or record runs of the exact target configuration.");
        return out;
    }
    const Component& comp = *changed.front();
    if (!comp.scalable) {
        out.reasons.push_back(std::string("a different ") + comp.name + " cannot be estimated from scaling");
        out.missing.push_back("Record runs of the exact target configuration.");
        return out;
    }
    const auto cap = lookup(base.fields, field::kFrameCap);
    if (!cap || *cap != "uncapped") {
        out.reasons.push_back("a frame cap hides what the hardware can do");
        out.missing.push_back("Record baseline and comparison runs with the frame rate uncapped.");
        return out;
    }

    const auto isComponentField = [&](const std::string& f) {
        return std::any_of(comp.fields.begin(), comp.fields.end(), [&](const char* x) { return f == x; });
    };
    std::map<std::string, std::string> fromValue, toValue;
    for (const char* f : comp.fields) {
        fromValue[f] = lookup(base.fields, f).value_or("");
        toValue[f] = lookup(req.target, f).value_or("");
    }
    out.transition = {{"component", comp.name}, {"from", fromValue}, {"to", toValue}};
    const auto side = [&](const RunDescriptor& r, const std::map<std::string, std::string>& want) {
        return std::all_of(want.begin(), want.end(), [&](const auto& kv) { return lookup(r.fields, kv.first).value_or("") == kv.second; });
    };
    // Test conditions outside the changed component must equal the baseline's.
    const auto sameTest = [&](const RunDescriptor& r) {
        for (const auto& name : allFields()) {
            if (fieldKind(name) != FieldKind::Condition || isComponentField(name)) continue;
            const auto a = lookup(base.fields, name), b = lookup(r.fields, name);
            if (!a || !b || *a != *b) return false;
        }
        return true;
    };

    Runs baseline;
    for (const auto* r : fit)
        if (!r->imported && sameConfiguration(compareFields(base.fields, r->fields))) baseline.push_back(r);

    // Pairs: within one context (everything but the changed component identical), the i-th A run with the i-th B run.
    std::map<std::string, std::pair<Runs, Runs>> contexts;
    for (const auto* r : fit) {
        if (!sameTest(*r)) continue;
        std::string key;
        bool complete = true;
        for (const auto& name : allFields()) {
            if (fieldKind(name) == FieldKind::Condition || isComponentField(name)) continue;
            const auto v = lookup(r->fields, name);
            if (!v && fieldRequired(name)) complete = false;
            key += name + "=" + v.value_or("?") + ";";
        }
        if (!complete) continue;
        if (side(*r, fromValue)) contexts[key].first.push_back(r);
        else if (side(*r, toValue)) contexts[key].second.push_back(r);
    }
    std::vector<Pair> pairs;
    for (const auto& [key, sides] : contexts)
        for (std::size_t i = 0; i < std::min(sides.first.size(), sides.second.size()); ++i)
            pairs.push_back({sides.first[i], sides.second[i]});
    // Oldest first; the newest pairs are held out, whatever their values are.
    std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) {
        const auto kx = std::make_pair(std::max(x.a->startUtc, x.b->startUtc), x.b->sessionId);
        const auto ky = std::make_pair(std::max(y.a->startUtc, y.b->startUtc), y.b->sessionId);
        return kx < ky;
    });
    const int n = static_cast<int>(pairs.size());
    const int held = std::max(c.minHoldoutPairs, (n + 2) / 4);
    if (static_cast<int>(baseline.size()) < c.minBaselineRuns) {
        out.missing.push_back("Record " + std::to_string(c.minBaselineRuns - static_cast<int>(baseline.size())) +
                              " more run(s) of today's setup (the baseline configuration).");
        out.reasons.push_back("too few baseline runs");
    }
    if (n - held < c.minTrainingPairs) {
        out.missing.push_back("Record or import " + std::to_string(c.minTrainingPairs + c.minHoldoutPairs - n) +
                              " more pair(s) that change only the " + comp.name + " (a run before and a run after); " +
                              std::to_string(n) + " available, " + std::to_string(c.minTrainingPairs + c.minHoldoutPairs) + " needed.");
        out.reasons.push_back("too few pairs for this change");
    }
    if (!out.reasons.empty()) return out;

    const auto baseAvg = values(baseline, d, kAvg);
    const auto [lo, hi] = std::minmax_element(baseAvg.begin(), baseAvg.end());
    if ((*hi - *lo) / median(baseAvg) > c.maxBaselineSpread) {
        out.reasons.push_back("the scene is unstable: the baseline runs vary too much");
        out.missing.push_back("Record the baseline again on a repeatable route.");
        return out;
    }

    const std::vector<Pair> train(pairs.begin(), pairs.end() - held), holdout(pairs.end() - held, pairs.end());
    std::string whyAvg, whyLow;
    out.avg = scaleMetric(baseline, train, holdout, d, kAvg, req.targetFps, c, whyAvg);
    out.low = scaleMetric(baseline, train, holdout, d, kLow, req.targetFps, c, whyLow);
    for (const auto* r : baseline) out.sources.emplace_back(r->sessionId, "baseline");
    for (const auto& p : train) {
        out.sources.emplace_back(p.a->sessionId, "train_a");
        out.sources.emplace_back(p.b->sessionId, "train_b");
    }
    for (const auto& p : holdout) {
        out.sources.emplace_back(p.a->sessionId, "holdout_a");
        out.sources.emplace_back(p.b->sessionId, "holdout_b");
    }
    if (out.avg.is_null()) {
        out.reasons.push_back(whyAvg);
        out.missing.push_back("Record more pairs on a repeatable route; the current ones do not predict each other well enough.");
        out.low = nullptr;
        return out;
    }
    out.usable = true;
    if (out.low.is_null()) out.caveats.push_back("No estimate for the 1% low: " + whyLow + ".");
    out.caveats.push_back(std::string("Scenario estimate: it assumes the measured effect of this ") + comp.name +
                          " change applies to your setup. It is not a probability.");
    const bool elsewhere = std::any_of(pairs.begin(), pairs.end(), [&](const Pair& p) {
        for (const auto& name : allFields())
            if (fieldKind(name) == FieldKind::Hardware && !isComponentField(name) && lookup(p.a->fields, name) != lookup(base.fields, name))
                return true;
        return false;
    });
    if (elsewhere) out.caveats.push_back("Some pairs were measured on different hardware; the effect may not carry over.");
    if (std::fabs(out.avg["ratios"]["median"].get<double>() - 1.0) < 0.03)
        out.caveats.push_back("The measured change made little difference (under 3 %).");
    return out;
}

const char* methodName(Method m) {
    switch (m) {
        case Method::Observed: return "observed";
        case Method::PairedScaling: return "paired_scaling";
        case Method::Auto: break;
    }
    return "auto";
}

}  // namespace

nlohmann::json predictConfigDocument(const PredictConfig& c) {
    return {{"version", kPredictConfigVersion},
            {"minRunsForRange", c.minRunsForRange},
            {"minRunsForPercentiles", c.minRunsForPercentiles},
            {"minBaselineRuns", c.minBaselineRuns},
            {"minTrainingPairs", c.minTrainingPairs},
            {"minHoldoutPairs", c.minHoldoutPairs},
            {"maxMedianHoldoutError", c.maxMedianHoldoutError},
            {"maxHoldoutError", c.maxHoldoutError},
            {"maxBaselineSpread", c.maxBaselineSpread},
            {"minEligibleFrames", c.minEligibleFrames},
            {"minActiveSeconds", c.minActiveSeconds},
            {"minCoverage", c.minCoverage},
            {"maxLossShare", c.maxLossShare}};
}

void to_json(nlohmann::json& j, const EstimateRequest& r) {
    j = {{"gameId", r.gameId},
         {"target", r.target},
         {"baselineSession", r.baselineSessionId ? nlohmann::json(*r.baselineSessionId) : nlohmann::json(nullptr)},
         {"targetFps", r.targetFps ? nlohmann::json(*r.targetFps) : nlohmann::json(nullptr)},
         {"method", methodName(r.method)}};
}

Result<EstimateRequest> estimateRequestFrom(const nlohmann::json& j) {
    try {
        EstimateRequest r;
        r.gameId = j.at("gameId").get<std::string>();
        r.target = j.at("target").get<FieldMap>();
        if (!j.at("baselineSession").is_null()) r.baselineSessionId = j.at("baselineSession").get<std::string>();
        if (!j.at("targetFps").is_null()) r.targetFps = j.at("targetFps").get<double>();
        const std::string m = j.at("method").get<std::string>();
        r.method = m == "observed" ? Method::Observed : m == "paired_scaling" ? Method::PairedScaling : Method::Auto;
        return r;
    } catch (const std::exception& e) {
        return makeError(ErrorCode::IntegrityError, Subsystem::Analysis, "A stored estimate request cannot be read.", e.what());
    }
}

nlohmann::json computeEstimate(const EstimateRequest& req, const std::vector<RunDescriptor>& runs, const PredictConfig& c) {
    // The domain: the best one every run of the game has, else the best one any run has.
    Runs all;
    for (const auto& r : runs) all.push_back(&r);
    std::optional<FrameDomain> domain = commonDomain(all);
    for (const auto d : {FrameDomain::AppFrame, FrameDomain::AppPresent, FrameDomain::Displayed}) {
        if (domain) break;
        if (std::any_of(all.begin(), all.end(), [&](const RunDescriptor* r) { return r->metrics.count(d) > 0; })) domain = d;
    }

    nlohmann::json out = {{"schema", kEstimateSchema},
                          {"methodVersion", kPredictVersion},
                          {"config", predictConfigDocument(c)},
                          {"request", req},
                          {"percentileConvention", kPercentileConvention},
                          {"domain", domain ? nlohmann::json(toString(*domain)) : nlohmann::json(nullptr)},
                          {"status", "insufficient_evidence"},
                          {"method", "none"},
                          {"intervalType", "none"},
                          {"avgFps", nullptr},
                          {"onePercentLowFps", nullptr},
                          {"measured", nullptr},
                          {"transition", nullptr},
                          {"independentRuns", 0},
                          {"localRuns", 0},
                          {"importedRuns", 0}};
    std::vector<std::string> reasons, missing, caveats;
    nlohmann::json excluded = nlohmann::json::array(), sources = nlohmann::json::array(), nearest = nlohmann::json::array();

    Runs fit;
    std::set<std::string> seen;
    for (const auto* r : all) {
        if (!domain || !seen.insert(r->sessionId).second) continue;
        if (const auto why = unfit(*r, *domain, c); !why.empty()) excluded.push_back({{"sessionId", r->sessionId}, {"reason", why}});
        else fit.push_back(r);
    }
    // Method 1/2 candidates: exactly the requested configuration.
    Runs exact;
    std::vector<std::pair<std::size_t, const RunDescriptor*>> near;
    for (const auto* r : fit) {
        const auto matrix = compareFields(req.target, r->fields);
        if (sameConfiguration(matrix)) exact.push_back(r);
        else near.emplace_back(differingFields(matrix).size() + unknownRequiredFields(matrix).size(), r);
    }
    std::stable_sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> targetUnknown;
    for (const auto& name : allFields())
        if (fieldRequired(name) && !req.target.count(name)) targetUnknown.push_back(name);

    const auto use = [&](const Runs& used) {
        int local = 0, imported = 0;
        for (const auto* r : used) (r->imported ? imported : local)++;
        out["independentRuns"] = local + imported;
        out["localRuns"] = local;
        out["importedRuns"] = imported;
        if (imported > 0) caveats.push_back("Imported records are included; they were not measured on this PC and are unverified.");
    };

    Scaling scaling;
    const bool wantScaling = domain && (req.method == Method::PairedScaling ||
                                        (req.method == Method::Auto && static_cast<int>(exact.size()) < c.minRunsForRange));
    if (wantScaling) scaling = tryScaling(req, runs, fit, *domain, c);

    const bool range = static_cast<int>(exact.size()) >= c.minRunsForRange;
    nlohmann::json measured = nullptr;
    if (!exact.empty())
        measured = {{"avgFps", observedBlock(exact, *domain, kAvg, req.targetFps, c)},
                    {"onePercentLowFps", observedBlock(exact, *domain, kLow, req.targetFps, c)}};

    if (scaling.usable && (req.method == Method::PairedScaling || !range)) {
        out["status"] = "estimated";
        out["method"] = "paired_scaling";
        out["intervalType"] = "widened_by_holdout";
        out["avgFps"] = scaling.avg;
        out["onePercentLowFps"] = scaling.low;
        out["transition"] = scaling.transition;
        out["measured"] = measured;
        std::set<std::string> ids;
        for (const auto& [id, role] : scaling.sources) {
            sources.push_back({{"sessionId", id}, {"role", role}});
            ids.insert(id);
        }
        for (const auto* r : exact)
            if (!measured.is_null()) sources.push_back({{"sessionId", r->sessionId}, {"role", "matched_run"}}), ids.insert(r->sessionId);
        Runs used;
        for (const auto* r : fit)
            if (ids.count(r->sessionId)) used.push_back(r);
        use(used);
        caveats.insert(caveats.end(), scaling.caveats.begin(), scaling.caveats.end());
        if (!exact.empty())
            caveats.push_back("This configuration has also been measured directly; prefer the measured values.");
    } else if (req.method != Method::PairedScaling && !exact.empty()) {
        out["status"] = "measured_reference";
        out["method"] = range ? "matched_range" : "exact_runs";
        out["intervalType"] = !range ? "observed_points"
                              : static_cast<int>(exact.size()) >= c.minRunsForPercentiles ? "empirical_p10_p90" : "observed_min_max";
        out["avgFps"] = measured["avgFps"];
        out["onePercentLowFps"] = measured["onePercentLowFps"];
        for (const auto* r : exact) sources.push_back({{"sessionId", r->sessionId}, {"role", "matched_run"}});
        use(exact);
        caveats.push_back("Historical measurements of this configuration; not a promise about a future run.");
        if (!range)
            missing.push_back("Record " + std::to_string(c.minRunsForRange - static_cast<int>(exact.size())) +
                              " more run(s) of this exact setup to get a range.");
        reasons.insert(reasons.end(), scaling.reasons.begin(), scaling.reasons.end());
        missing.insert(missing.end(), scaling.missing.begin(), scaling.missing.end());
    } else {
        out["measured"] = measured;
        out["transition"] = scaling.transition;
        reasons.insert(reasons.end(), scaling.reasons.begin(), scaling.reasons.end());
        missing.insert(missing.end(), scaling.missing.begin(), scaling.missing.end());
        if (runs.empty()) reasons.push_back("no recorded runs of this game");
        else if (exact.empty()) reasons.push_back("this exact configuration has not been measured");
        if (!targetUnknown.empty()) missing.push_back("State these settings in the request: " + join(targetUnknown) + ".");
        if (req.method != Method::PairedScaling)
            missing.push_back("Record " + std::to_string(c.minRunsForRange) + " runs of this exact setup on the same route (or import such records).");
    }

    // Nearby evidence, shown separately when there is no number for the requested configuration.
    if (out["status"] == "insufficient_evidence") {
        for (std::size_t i = 0; i < near.size() && i < 3; ++i) {
            const auto matrix = compareFields(req.target, near[i].second->fields);
            nlohmann::json diffs = nlohmann::json::array();
            for (const auto& d : matrix)
                if (d.result != FieldMatch::Match)
                    diffs.push_back({{"field", d.field},
                                     {"requested", d.baseline ? nlohmann::json(*d.baseline) : nlohmann::json(nullptr)},
                                     {"recorded", d.candidate ? nlohmann::json(*d.candidate) : nlohmann::json(nullptr)},
                                     {"result", fieldMatchName(d.result)}});
            nearest.push_back({{"sessionId", near[i].second->sessionId}, {"compatibility", diffs}});
        }
        // A mismatch: the closest evidence differs only in things that are not a choice (version, collector, variant).
        if (req.method != Method::PairedScaling && !near.empty()) {
            const auto matrix = compareFields(req.target, near.front().second->fields);
            const auto differing = differingFields(matrix);
            const std::set<std::string> involuntary = {field::kBuild, field::kCollector, field::kWarmup, field::kGpuVram, field::kFormFactor};
            if (!differing.empty() && unknownRequiredFields(matrix).empty() &&
                std::all_of(differing.begin(), differing.end(), [&](const std::string& f) { return involuntary.count(f) > 0; })) {
                out["status"] = "mismatch";
                reasons.push_back("the closest runs differ in " + join(differing));
            }
        }
    }
    for (const auto& name : {field::kFrameCap}) {
        const auto v = lookup(req.target, name);
        if (v && v->rfind("capped", 0) == 0) caveats.push_back("The requested configuration is frame capped; rates at the cap do not show headroom.");
    }

    out["sources"] = sources;
    out["reasons"] = reasons;
    out["missingEvidence"] = missing;
    out["caveats"] = caveats;
    out["excluded"] = excluded;
    out["nearest"] = nearest;
    return out;
}

}  // namespace ludoris::analysis::predict
