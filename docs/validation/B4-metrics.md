# B4.1-B4.3 validation: frame metrics, downsampling, hitch detector

Date: 2026-12-22. Algorithm versions: `metrics/1.0.0`, `hitch/1.0.0`, convention label `percentile_reciprocal`
(from `src\analysis\analysis_version.h`).

## What was built (all under `src\analysis\metrics\`, library `ludoris_analysis`)

| File | Content |
|---|---|
| `frame_series.h/.cpp` | `FrameSeries` (immutable), `FrameSeries::build(domain, rows)` (pure) and `loadFrameSeries(Connection&, SessionId, streamSid, domain)` (the only I/O). |
| `frame_selection.h/.cpp` | Eligibility rules and window selection shared by metrics and hitches; exclusion reasons. |
| `frame_metrics.h/.cpp` | `computeFrameMetrics` producing `FrameMetrics` (+ JSON). |
| `downsample.h/.cpp` | `downsample` (generic timed values) and `downsampleFrameTimes`. |
| `hitch_detector.h/.cpp` | `detectHitches` producing `HitchReport` (+ JSON). |
| `stat_util.h` | Compensated sum, median, exact-integer nearest-rank index. |

Tests are in `tests\metrics\` (57 tests, label `metrics`, target `ludoris_metrics_tests`): `frame_metrics_test.cpp` (23),
`downsample_test.cpp` (9), `hitch_test.cpp` (18), `frame_series_store_test.cpp` (7, real SQLite in a temp dir),
plus `metrics_test_support.h` (row builders and the naive recomputation).

### B4.1 frame metrics
- n = eligible intervals, active seconds = sum(d)/1000, average FPS = 1000 n / sum(d) (compensated sum in arrival order).
- P50/P95/P99/P99.9 are nearest rank, index `ceil(p n) - 1`, computed in exact integer arithmetic (per-mille numerators), so
  0.999 x 1000 cannot round to rank 1000.
- 1% low = 1000/P99, Unknown when n < 100; 0.1% low = 1000/P99.9, Unknown when n < 1000. Unknown is a `Measured<double>` with
  null value, status `unsupported` and reason `insufficient_sample: ...`; an empty selection gives status `not_collected`.
  P99.9 itself is still reported below 1000 intervals, with a reason note that it is not resolved.
- Min, max, target-budget stats (frames over, time over, count and duration; strict `>` against 1000/target), coverage,
  histogram (400 bins of 0.25 ms to 100 ms plus overflow count and duration), exclusion counts by reason, duplicates removed,
  lost frames, dropped presents, quality (`none | low_sample | limited_tail | ok`) with notes.
- Eligibility (first matching reason): `invalid_duration` (zero, negative, NaN, inf), `incomplete_interval`
  (stored flag bit 1), `crosses_gap` (first interval after a gap), `frame_type_mismatch` (generated frame in an application
  domain, application frame in the generated domain), `not_displayed` (dropped present in the displayed domain).
  Slow frames are never filtered.

### B4.2 downsampling
Fixed-width buckets, `width = ceil(window / maxBuckets)` ns, at most `maxBuckets` buckets, last bucket includes `endNs`.
Each bucket reports count, min, max, mean (null when empty), `containsGap`, `empty`, `invalidCount`. No smoothing and no
interpolation; the result does not depend on sample order.

### B4.3 hitch detector
Exactly the specified rule: context = eligible same-segment neighbours within +-1 s (inclusive) excluding the frame;
median (mean of the two middle values for an even count), raw MAD; hitch iff `d >= max(1.5 budget, 2 median, 25 ms)` and
`d > median + 3 max(MAD, 0.5 ms)`. Fewer than 10 neighbours means low context: the budget replaces the median, MAD is 0,
event flagged `low_context`. Events closer than 100 ms (gap = next interval start minus previous timestamp, strict `<`) merge
within a segment. Events carry peak (time, seq, ms), start/end, excess, baseline, detector version and per-frame evidence.
Target misses are a separate summary (count, duration, share of eligible intervals).

## Commands run and actual results
```
powershell -File tools\check-placeholders.ps1                -> check-placeholders: OK
. .\tools\dev-env.ps1; cmake --build --preset x64-debug --target ludoris_metrics_tests   -> built, /W4 /WX clean
out\build\x64-debug\bin\ludoris_metrics_tests.exe            -> 57 tests from 4 suites, PASSED (6.2 s)
ctest --test-dir out\build\x64-debug -L metrics              -> 100% tests passed out of 57
cmake --build --preset x64-asan --target ludoris_metrics_tests
out\build\x64-asan\bin\ludoris_metrics_tests.exe             -> 57 tests, PASSED (5.9 s), no ASan reports
```

Independent recomputation: the test code computes every statistic with a separate naive implementation (percentile by its
definition "smallest value with at least p of the values <= it", compared in integers; plain sums; a per-bin histogram scan;
a per-bucket scan for downsampling; a neighbour count for hitch context) and compares on: the `[10,20,20,50]` fixture
(40 FPS, P50 20, P99 50, 1% low Unknown), a 2000-frame shuffled fixture (d = k/10 ms) with exact ranks 1000/1900/1980/1998, a
1500-frame shuffled fixture loaded from SQLite, exact-count boundaries (n = 99/100/999/1000), and ten randomised sizes.

## Spec ambiguities resolved
- **Segment and gap data.** `frame_intervals.flags` is always 0 today and no segment table exists. A new segment begins at a
  frame whose flags carry bit 2 (`kFrameFlagGapBefore`), whose `seq` jumps forward (skipped rows counted as lost frames), or
  whose timestamp goes backwards (clock regression). The frame that starts a segment is excluded as `crosses_gap`
  (conservative: its interval may span the gap). Bit 1 (`kFrameFlagIncomplete`) marks an incomplete interval (first interval).
- **Row order.** Arrival order is ascending stored `seq`; rows passed in another order are re-sorted (count reported).
  Exact duplicates are rows repeating a `seq`; equal durations with distinct `seq` are always kept.
- **Interval placement.** An interval spans `[elapsed - duration, elapsed]` (PresentMon frame times end at the frame's own
  timestamp). The default selection window is `[earliest interval start, latest timestamp]`; an explicit window selects frames
  whose whole interval lies inside it.
- **Coverage** = sum(eligible d) / window duration, clamped to 1 and flagged inconsistent when the ratio exceeds 1 by more than
  rounding (1e-6 plus 1 ms of slack).
- **Unknown status.** `MetricStatus` has no "insufficient" value, so under-sampled tails use `unsupported` (with a reason
  starting `insufficient_sample`) and a missing result uses `not_collected`.
- **Target budget share.** "Time over budget" = sum of the durations of intervals longer than the budget divided by sum(d).
- **Hitch details the text leaves open:** MAD is not scaled by 1.4826; at least 10 neighbours are needed (`minContextFrames`);
  with neither enough context nor a target the median is unknown, only the 25 ms floor applies, and the baseline is null;
  excess = sum over hitch frames of (d - baseline); an event's baseline is that of its peak frame.
- **Domain semantics.** Dropped presents stay eligible in `app_frame`/`app_present` (and are counted in `droppedPresents`),
  and are excluded from `displayed`. `Unknown` frame type is accepted in every domain.

## Limitations
- `loadFrameSeries` does not read the `events` table; discontinuities are derived from flags, sequence jumps and timestamp
  regressions only. If capture later writes segment markers (for example from `qpc_regression` events) they must be mapped into
  `kFrameFlagGapBefore`, or the loader extended.
- Insufficient-context handling counts neighbours, not time coverage; a context that is sparse in time but has 10 frames passes.
- Percentile selection sorts a copy (O(n log n)); hitch evaluation is O(w) per candidate frame of 25 ms or more.
- Real-session and raw-CSV cross-check tests are deliberately not part of this work package (the lead adds them).
- No UI, CLI or service wiring (B4.7/B4.8).
