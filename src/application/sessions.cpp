#include "sessions.h"

#include "../analysis/compare/comparison_service.h"
#include "../storage/preferences.h"
#include "format.h"

#include <algorithm>
#include <set>
#include <cmath>
#include <cstdio>

namespace ludoris::application {
namespace {

std::string upscalerText(UpscalerMode mode) {
    switch (mode) {
        case UpscalerMode::Native: return "Native";
        case UpscalerMode::DlssQuality: return "DLSS Quality";
        case UpscalerMode::DlssBalanced: return "DLSS Balanced";
        case UpscalerMode::DlssPerformance: return "DLSS Performance";
        case UpscalerMode::DlssUltraPerformance: return "DLSS Ultra Performance";
        case UpscalerMode::DlssDlaa: return "DLAA";
        case UpscalerMode::Fsr: return "FSR";
        case UpscalerMode::Xess: return "XeSS";
        case UpscalerMode::Other: return "Other upscaler";
        case UpscalerMode::Unknown: break;
    }
    return {};
}

std::string join(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& part : parts) {
        if (part.empty()) continue;
        if (!out.empty()) out += kDot;
        out += part;
    }
    return out;
}

std::string scaleText(const TestConditions& c) {
    if (!c.renderScale.value || std::fabs(*c.renderScale.value - 1.0) < 0.001) return {};
    return std::to_string(static_cast<int>(std::lround(*c.renderScale.value * 100))) + "% scale";
}

std::string resolutionOf(const TestConditions& c) {
    return c.width.value && c.height.value ? resolutionText(*c.width.value, *c.height.value) : std::string();
}

}  // namespace

const char* roleName(RunRole role) {
    switch (role) {
        case RunRole::Baseline: return "Baseline";
        case RunRole::Retest: return "Retest";
        case RunRole::FollowUp: return "Follow-up";
        case RunRole::Imported: return "Imported";
        case RunRole::Unfinished: return "Unfinished";
    }
    return "";
}

std::string resolutionText(int width, int height) {
    if (width == 3840 && height == 2160) return "4K";
    if (width == 2560 && height == 1440) return "1440p";
    if (width == 1920 && height == 1080) return "1080p";
    if (width == 1280 && height == 720) return "720p";
    return std::to_string(width) + "\xC3\x97" + std::to_string(height);
}

std::string fullSettingsText(const TestConditions& c) {
    std::vector<std::string> parts{resolutionOf(c)};
    if (c.qualityPreset.value) parts.push_back(*c.qualityPreset.value);
    if (c.upscaler.value) parts.push_back(upscalerText(*c.upscaler.value));
    parts.push_back(scaleText(c));
    if (c.frameGeneration.value == OnOffUnknown::On) parts.push_back("Frame generation on");
    if (c.rayTracing.value == RayTracingMode::Off) parts.push_back("Ray tracing off");
    if (c.rayTracing.value == RayTracingMode::On) parts.push_back("Ray tracing on");
    if (c.rayTracing.value == RayTracingMode::PathTracing) parts.push_back("Path tracing");
    return join(parts);
}

std::string runTitle(const TestConditions& c, const std::optional<std::string>& label) {
    if (label && !label->empty()) return *label;
    std::vector<std::string> parts;
    if (c.upscaler.value && *c.upscaler.value != UpscalerMode::Native && *c.upscaler.value != UpscalerMode::Unknown) {
        parts.push_back(upscalerText(*c.upscaler.value));
        parts.push_back(resolutionOf(c));
    } else {
        parts.push_back(resolutionOf(c));
        if (c.qualityPreset.value) parts.push_back(*c.qualityPreset.value);
    }
    parts.push_back(scaleText(c));
    const std::string title = join(parts);
    return title.empty() ? "Recording" : title;
}

TestConditions storedConditions(const nlohmann::json& conditions) {
    TestConditions out;
    if (!conditions.is_object() || conditions.empty()) return out;
    try {
        from_json(conditions, out);
    } catch (const std::exception&) {
        return TestConditions{};
    }
    return out;
}

Result<HistoryView> loadHistory(storage::Store& store, const GameId& game, const Now& now) {
    HistoryView view;
    view.game = game;

    std::vector<storage::SessionRow> rows;
    std::set<std::string> leftOut;
    {
        auto guard = store.lock();
        LUDORIS_TRY(excluded, storage::sessions::excludedForGame(guard.db(), game));
        leftOut.insert(excluded.value().begin(), excluded.value().end());
        LUDORIS_TRY(profileResult, storage::games::get(guard.db(), game));
        auto& profile = profileResult.value();
        view.gameName = profile.profile.displayName;
        LUDORIS_TRY(allResult, storage::sessions::forGame(guard.db(), game));
        auto& all = allResult.value();
        rows = std::move(all);
    }
    // A recording that cannot be analysed (no frames, for example) is still listed, without figures.
    for (const auto& s : rows)
        if (s.state == CaptureState::Completed && s.origin == SessionOrigin::Local)
            (void)analysis::ensureAnalyzed(store, s.id);

    storage::PreferenceService preferences(store);
    if (auto retain = preferences.get("capture.retain_raw"); retain && retain.value().value.is_boolean())
        view.retainRaw = retain.value().value.get<bool>();

    analysis::GameRuns runs;
    {
        auto guard = store.lock();
        LUDORIS_TRY(loadedResult, analysis::loadGameRuns(guard.db(), game));
        auto& loaded = loadedResult.value();
        runs = std::move(loaded);
    }

    std::stable_sort(rows.begin(), rows.end(), [](const storage::SessionRow& a, const storage::SessionRow& b) {
        return (a.startUtc ? a.startUtc->value : 0) < (b.startUtc ? b.startUtc->value : 0);
    });

    struct Entry {
        std::string route;
        RunRow row;
        std::int64_t start = 0;
    };
    std::vector<Entry> entries;
    for (const auto& s : rows) {
        // A capture that was called off has nothing to show.
        if (s.state == CaptureState::Canceled || s.state == CaptureState::Discarded) continue;
        const TestConditions conditions = storedConditions(s.conditions);
        const auto run = std::find_if(runs.runs.begin(), runs.runs.end(),
                                      [&](const analysis::RunDescriptor& r) { return r.sessionId == s.id.toString(); });
        Entry e;
        e.route = conditions.routeId;
        e.start = s.startUtc ? s.startUtc->value : 0;
        e.row.id = s.id;
        e.row.completed = s.state == CaptureState::Completed;
        e.row.included = !leftOut.count(s.id.toString());
        e.row.title = runTitle(conditions, s.label);
        e.row.duration = duration(s.activeDurationNs);
        if (run != runs.runs.end()) {
            if (const auto domain = analysis::commonDomain({&*run})) {
                const auto& m = run->metrics.at(*domain);
                e.row.avgFps = m.avgFps;
                e.row.onePercentLowFps = m.onePercentLowFps;
            }
        }
        if (s.origin == SessionOrigin::Imported) e.row.role = RunRole::Imported;
        else if (s.state != CaptureState::Completed) e.row.role = RunRole::Unfinished;
        else if (s.kind == SessionKind::Detailed) e.row.role = RunRole::FollowUp;
        else if (run != runs.runs.end()) {
            // The newest earlier baseline or retest of the same route that differs in one stated setting.
            for (auto earlier = entries.rbegin(); earlier != entries.rend(); ++earlier) {
                if (earlier->route != e.route || (earlier->row.role != RunRole::Baseline && earlier->row.role != RunRole::Retest)) continue;
                const auto other = std::find_if(runs.runs.begin(), runs.runs.end(), [&](const analysis::RunDescriptor& r) {
                    return r.sessionId == earlier->row.id.toString();
                });
                if (other == runs.runs.end()) continue;
                const auto matrix = analysis::compareFields(other->fields, run->fields);
                if (analysis::differingFields(matrix).size() != 1) continue;
                e.row.role = RunRole::Retest;
                e.row.compareWith = earlier->row.id;
                view.latestRetest = std::make_pair(earlier->row.id, s.id);
                break;
            }
        }
        const std::string when = e.start ? day(UtcMicros(e.start), now.utc, now.offsetMinutes) : std::string(kDash);
        e.row.subtitle = std::string(roleName(e.row.role)) + kDot + when;
        entries.push_back(std::move(e));
    }

    // Newest first; a route's group is placed by its newest run.
    for (auto e = entries.rbegin(); e != entries.rend(); ++e) {
        const std::string title = e->route.empty() ? std::string("No route named") : std::string("Same route") + kDot + e->route;
        auto group = std::find_if(view.groups.begin(), view.groups.end(), [&](const RunGroup& g) { return g.title == title; });
        if (group == view.groups.end()) {
            view.groups.push_back({title, {}});
            group = std::prev(view.groups.end());
        }
        group->runs.push_back(e->row);
        ++view.runs;
    }
    return view;
}

}  // namespace ludoris::application
