#pragma once
// B4.1: which intervals of a FrameSeries count. Shared by the metrics and the hitch detector so both see exactly the
// same eligible set.
//
// An interval is eligible when it has a finite, positive duration, is not marked incomplete, does not cross a segment
// gap, and belongs to the series domain (generated frames never count in an application domain and vice versa; a
// presented-but-never-displayed frame never counts in the displayed domain). Slow frames are never filtered out.
// The first match in the order below names the exclusion reason.
#include "frame_series.h"

#include <array>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

namespace ludoris::analysis {

enum class ExcludeReason {
    InvalidDuration = 0,   // zero, negative, NaN or infinite
    IncompleteInterval,    // flagged incomplete (for example a truncated first interval)
    CrossesGap,            // first interval after a restart, missing segment, lost rows or a clock regression
    FrameTypeMismatch,     // generated frame in an application domain, or application frame in the generated domain
    NotDisplayed,          // dropped present inside the displayed domain
};
inline constexpr std::size_t kExcludeReasonCount = 5;
std::string_view excludeReasonName(ExcludeReason r);

// A window end meaning "to the end of the recording" (used when only a warmup is skipped). The selection reports the last
// recorded timestamp as its end, so durations and coverage never include time that was not recorded.
inline constexpr std::int64_t kOpenEndNs = std::numeric_limits<std::int64_t>::max();

struct SelectionWindow {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;   // must be greater than startNs
};

struct FrameSelection {
    std::int64_t windowStartNs = 0;
    std::int64_t windowEndNs = 0;
    std::vector<std::size_t> selected;   // indices into FrameSeries::frames() that fall in the window
    std::vector<std::size_t> eligible;   // the eligible subset, in series order
    std::array<std::int64_t, kExcludeReasonCount> excluded{};
    std::int64_t droppedPresents = 0;    // selected frames whose present was never displayed (reported, not erased)
};

// Interval start of a frame in ns (timestamp minus duration); the timestamp itself when the duration is invalid.
std::int64_t intervalStartNs(const FrameRecord& f);

// Classifies one frame; nullopt = eligible.
std::optional<ExcludeReason> exclusionReason(const FrameRecord& f, FrameDomain domain);

// Without a window the selection is the whole series and its window is [earliest interval start, latest timestamp].
// With a window a frame is selected when its whole interval lies inside it.
Result<FrameSelection> selectFrames(const FrameSeries& series, const std::optional<SelectionWindow>& window);

}  // namespace ludoris::analysis
