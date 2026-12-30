#include "findings.h"

#include "../analysis/compare/comparison_service.h"
#include "../analysis/services/diagnostic_service.h"
#include "../analysis/services/session_service.h"
#include "format.h"
#include "settings_capture.h"

#include <algorithm>
#include <cmath>

namespace ludoris::application {
namespace {

// A change smaller than this is not told apart from run-to-run noise.
constexpr double kNoticeablePercent = 3.0;

struct RunFacts {
    storage::SessionRow session;
    std::string gameName;
};

Result<RunFacts> facts(storage::Store& store, const SessionId& id) {
    auto guard = store.lock();
    RunFacts out;
    LUDORIS_TRY(sessionResult, storage::sessions::get(guard.db(), id));
    auto& session = sessionResult.value();
    out.session = std::move(session);
    LUDORIS_TRY(profileResult, storage::games::get(guard.db(), out.session.gameId));
    auto& profile = profileResult.value();
    out.gameName = profile.profile.displayName;
    return out;
}

std::string testTitle(const std::string& rule) {
    if (rule == "D01" || rule == "D02") return "Lower render resolution";
    if (rule == "D05") return "Lower texture quality";
    if (rule == "D06") return "Record the route in detail";
    if (rule == "D08") return "Play the route again";
    if (rule == "D11") return "Lift the frame cap";
    if (rule == "D13") return "Check VSync and refresh rate";
    if (rule == "D15") return "Close one overlay";
    if (rule == "D16") return "Compare without frame generation";
    if (rule == "D04" || rule == "D12") return "Close other programs";
    if (rule == "D10") return "Let the PC cool first";
    return "Repeat the route";
}

std::vector<std::pair<std::string, std::string>> settingsOf(const TestConditions& c) {
    const auto orUnknown = [](std::string text) { return text.empty() ? std::string("Not stated") : text; };
    std::string size;
    if (c.width.value && c.height.value)
        size = std::to_string(*c.width.value) + " \xC3\x97 " + std::to_string(*c.height.value);
    std::string scale;
    if (c.renderScale.value) scale = std::to_string(static_cast<int>(std::lround(*c.renderScale.value * 100))) + "%";
    TestConditions upscalerOnly;
    upscalerOnly.upscaler = c.upscaler;
    std::string frameGeneration;
    if (c.frameGeneration.value == OnOffUnknown::On) frameGeneration = "On";
    if (c.frameGeneration.value == OnOffUnknown::Off) frameGeneration = "Off";
    return {{"Display resolution", orUnknown(size)},
            {"Upscaling", orUnknown(fullSettingsText(upscalerOnly))},
            {"Render scale", orUnknown(scale)},
            {"Frame generation", orUnknown(frameGeneration)},
            {"Quality preset", orUnknown(c.qualityPreset.value.value_or(std::string()))}};
}

Badge badgeOf(const std::string& confidence) {
    if (confidence == "observed") return Badge::Observed;
    if (confidence == "likely") return Badge::Likely;
    if (confidence == "possible") return Badge::Possible;
    return Badge::Unresolved;
}

std::vector<std::string> strings(const nlohmann::json& j, const char* key) {
    std::vector<std::string> out;
    if (const auto it = j.find(key); it != j.end() && it->is_array())
        for (const auto& value : *it)
            if (value.is_string()) out.push_back(value.get<std::string>());
    return out;
}

std::string changedName(const std::string& field) {
    std::string out = field;
    std::replace(out.begin(), out.end(), '_', ' ');
    return out;
}

}  // namespace

const char* badgeText(Badge badge) {
    switch (badge) {
        case Badge::Observed: return "Observed";
        case Badge::Likely: return "Likely";
        case Badge::Possible: return "Possible";
        case Badge::Unresolved: return "Unresolved";
        case Badge::Clear: return "No clear pressure";
    }
    return "";
}

Result<FindingsView> loadFindings(storage::Store& store, const SessionId& id) {
    LUDORIS_CHECK(analysis::ensureAnalyzed(store, id));
    LUDORIS_TRY(runResult, facts(store, id));
    auto& run = runResult.value();
    FindingsView view;
    view.session = id;
    view.game = run.session.gameId;
    view.conditions = storedConditions(run.session.conditions);
    view.subtitle = run.gameName + " / " + runTitle(view.conditions, run.session.label);

    analysis::DiagnosticService diagnostics(store);
    LUDORIS_TRY(findingsResult, diagnostics.findings(id));
    auto& findings = findingsResult.value();
    analysis::SessionService sessions(store);
    LUDORIS_TRY(detailResult, sessions.frameDetail(id));
    auto& detail = detailResult.value();

    bool stallsExplained = false;
    std::vector<FindingRow> cleared;
    for (const auto& f : findings) {
        const std::string state = f.value("state", "");
        // Frame generation is a setting, not a problem that can be "clear": it is listed only where it was seen.
        if (f.value("ruleId", "") == "D16" && state != "triggered") continue;
        FindingRow row;
        row.ruleId = f.value("ruleId", "");
        row.title = f.value("title", "");
        row.alternatives = strings(f, "alternatives");
        row.limitations = strings(f, "limitations");
        if (state == "triggered") {
            row.badge = badgeOf(f.value("confidence", ""));
            row.text = f.value("plain", "");
            stallsExplained = stallsExplained || row.ruleId == "D06" || row.ruleId == "D07";
            view.findings.push_back(std::move(row));
            const std::string retest = f.value("retest", "");
            if (!view.next && !retest.empty())
                view.next = NextTest{f.value("ruleId", ""), testTitle(f.value("ruleId", "")), retest, settingsOf(view.conditions)};
        } else if (state == "not_triggered") {
            // Memory is what players ask about first, so its absence is stated on its own.
            if (row.ruleId == "D05") {
                row.badge = Badge::Clear;
                row.title = "Memory capacity";
                row.text = f.value("reason", "");
                cleared.push_back(std::move(row));
            } else {
                view.alsoClear.push_back(row.title);
            }
        } else if (state == "not_evaluable") {
            view.notChecked.emplace_back(row.title, f.value("reason", ""));
        }
    }

    if (!detail.hitches.empty()) {
        const auto longest = std::max_element(detail.hitches.begin(), detail.hitches.end(),
                                              [](const auto& a, const auto& b) { return a.peakMs < b.peakMs; });
        view.traceSeconds = static_cast<double>(longest->peakNs) / 1e9;
        if (!stallsExplained) {
            FindingRow row;
            row.title = "Short stalls during play";
            row.badge = Badge::Unresolved;
            row.text = std::to_string(detail.hitches.size()) + (detail.hitches.size() == 1 ? " stall" : " stalls") +
                       ", the longest " + number(longest->peakMs, 1) + " ms at " + clock(*view.traceSeconds) +
                       ". No check could attribute " + (detail.hitches.size() == 1 ? "it." : "them.");
            view.findings.push_back(std::move(row));
        }
    }
    view.findings.insert(view.findings.end(), cleared.begin(), cleared.end());
    return view;
}

Result<RetestView> loadRetest(storage::Store& store, const SessionId& baseline, const SessionId& candidate) {
    analysis::ComparisonService comparisons(store);
    LUDORIS_TRY(resultResult, comparisons.compare(baseline, candidate));
    auto& result = resultResult.value();
    LUDORIS_TRY(beforeResult, facts(store, baseline));
    auto& before = beforeResult.value();
    LUDORIS_TRY(afterResult, facts(store, candidate));
    auto& after = afterResult.value();
    const TestConditions was = storedConditions(before.session.conditions);
    const TestConditions now = storedConditions(after.session.conditions);

    RetestView view;
    view.game = before.session.gameId;
    view.baseline = baseline;
    view.candidate = candidate;
    view.baselineTitle = runTitle(was, before.session.label);
    view.candidateTitle = runTitle(now, after.session.label);
    view.subtitle = before.gameName + " / " + (was.routeId.empty() ? std::string("Route not named") : was.routeId) + kDot +
                    duration(before.session.activeDurationNs) + " and " + duration(after.session.activeDurationNs) + " runs";
    view.caveats = strings(result, "caveats");
    LUDORIS_TRY(settingChanges, sessionSettingChanges(store, baseline, candidate));
    view.settingChanges = std::move(settingChanges.value());

    const auto changed = strings(result, "changedConditions");
    if (changed.empty()) {
        view.tag = "No setting changed";
        view.sameText = "Both runs state the same settings.";
    } else if (changed.size() == 1) {
        view.tag = "One setting changed";
        view.sameText = "Only the " + changedName(changed.front()) + " differs between the stated settings.";
    } else {
        view.tag = std::to_string(changed.size()) + " settings changed";
        view.sameText = "Several things differ, so the runs cannot show which of them mattered: ";
        for (std::size_t i = 0; i < changed.size(); ++i) view.sameText += (i ? ", " : "") + changedName(changed[i]);
        view.sameText += ".";
    }

    const auto change = [&](const char* title, const char* metric) {
        MetricChange out;
        out.title = title;
        for (const auto& delta : result.value("deltas", nlohmann::json::array())) {
            if (delta.value("metric", "") != metric) continue;
            const auto read = [&](const char* key) -> std::optional<double> {
                const auto it = delta.find(key);
                if (it == delta.end() || !it->is_number()) return std::nullopt;
                return it->get<double>();
            };
            out.baseline = read("baseline");
            out.candidate = read("candidate");
            out.percent = read("percent");
        }
        return out;
    };
    MetricChange average = change("Average FPS", "avg_fps");
    MetricChange low = change("1% low", "one_percent_low_fps");

    const auto direction = [](const std::optional<double>& percent) {
        if (!percent) return 0;
        return *percent > kNoticeablePercent ? 1 : *percent < -kNoticeablePercent ? -1 : 0;
    };
    const int overall = direction(average.percent), slow = direction(low.percent);
    average.text = !average.percent ? "The average could not be compared."
                   : overall > 0    ? "The average rose."
                   : overall < 0    ? "The average fell."
                                    : "The average barely moved.";
    low.text = !low.percent ? "There are not enough slow frames in one run to compare."
               : slow > 0   ? "The slowest frames improved."
               : slow < 0   ? "The slowest frames got worse."
                            : "The slowest frames barely changed.";
    if (now.targetFps && average.candidate)
        average.text += *average.candidate >= *now.targetFps ? " It met the " + number(*now.targetFps, 0) + " FPS target."
                                                            : " It is short of the " + number(*now.targetFps, 0) + " FPS target.";

    for (const auto& delta : result.value("deltas", nlohmann::json::array()))
        if (delta.value("metric", "") == "hitch_count" && delta.contains("candidate") && delta["candidate"].is_number())
            view.hitches = delta["candidate"].get<double>() > 0;

    if (!average.percent) view.headline = "Not enough data to compare";
    else if (overall > 0 && slow > 0) view.headline = "Faster overall and in the slow frames";
    else if (overall > 0 && slow < 0) view.headline = "Faster on average, rougher in the slow frames";
    else if (overall > 0) view.headline = "Faster on average";
    else if (overall < 0) view.headline = "Slower after the change";
    else view.headline = "No clear difference";
    if (view.hitches) view.headline += ", with stalls still visible";
    view.text = "This is one pair of runs. Repeat the route to see whether the difference holds";
    view.text += view.hitches ? " and whether the stalls return at the same places." : ".";
    view.metrics = {std::move(average), std::move(low)};
    return view;
}

}  // namespace ludoris::application
