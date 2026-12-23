#include "frame_selection.h"

#include "stat_util.h"

#include <algorithm>
#include <limits>

namespace ludoris::analysis {

std::string_view excludeReasonName(ExcludeReason r) {
    switch (r) {
        case ExcludeReason::InvalidDuration: return "invalid_duration";
        case ExcludeReason::IncompleteInterval: return "incomplete_interval";
        case ExcludeReason::CrossesGap: return "crosses_gap";
        case ExcludeReason::FrameTypeMismatch: return "frame_type_mismatch";
        case ExcludeReason::NotDisplayed: return "not_displayed";
    }
    return "invalid";
}

std::int64_t intervalStartNs(const FrameRecord& f) {
    if (!isValidDuration(f.durationMs) || f.durationMs > 9.0e12) return f.elapsedNs;  // beyond ~100 days is not a frame time
    const long long ns = std::llround(f.durationMs * 1.0e6);
    return f.elapsedNs - static_cast<std::int64_t>(ns);
}

std::optional<ExcludeReason> exclusionReason(const FrameRecord& f, FrameDomain domain) {
    if (!isValidDuration(f.durationMs)) return ExcludeReason::InvalidDuration;
    if ((f.flags & kFrameFlagIncomplete) != 0) return ExcludeReason::IncompleteInterval;
    if (f.gapBefore) return ExcludeReason::CrossesGap;
    if (domain == FrameDomain::Generated) {
        if (f.frameType == FrameType::Application) return ExcludeReason::FrameTypeMismatch;
    } else if (f.frameType == FrameType::Generated) {
        return ExcludeReason::FrameTypeMismatch;
    }
    if (domain == FrameDomain::Displayed && f.outcome == DisplayOutcome::Dropped) return ExcludeReason::NotDisplayed;
    return std::nullopt;
}

Result<FrameSelection> selectFrames(const FrameSeries& series, const std::optional<SelectionWindow>& window) {
    FrameSelection sel;
    const auto& frames = series.frames();
    if (window) {
        if (window->endNs <= window->startNs) {
            return makeError(ErrorCode::InvalidArgument, Subsystem::Analysis, "The selected window must have a positive length.",
                             "window end is not after its start");
        }
        sel.windowStartNs = window->startNs;
        sel.windowEndNs = window->endNs;
        if (window->endNs == kOpenEndNs) {
            sel.windowEndNs = window->startNs;   // stays empty when the recording is shorter than the skipped part
            for (const FrameRecord& f : frames) sel.windowEndNs = std::max(sel.windowEndNs, f.elapsedNs);
        }
    } else if (!frames.empty()) {
        std::int64_t lo = std::numeric_limits<std::int64_t>::max();
        std::int64_t hi = std::numeric_limits<std::int64_t>::min();
        for (const FrameRecord& f : frames) {
            lo = std::min(lo, intervalStartNs(f));
            hi = std::max(hi, f.elapsedNs);
        }
        sel.windowStartNs = lo;
        sel.windowEndNs = hi;
    }
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const FrameRecord& f = frames[i];
        if (window && (intervalStartNs(f) < window->startNs || f.elapsedNs > window->endNs)) continue;
        sel.selected.push_back(i);
        if (f.outcome == DisplayOutcome::Dropped) ++sel.droppedPresents;
        const auto reason = exclusionReason(f, series.domain());
        if (reason) ++sel.excluded[static_cast<std::size_t>(*reason)];
        else sel.eligible.push_back(i);
    }
    return sel;
}

}  // namespace ludoris::analysis
