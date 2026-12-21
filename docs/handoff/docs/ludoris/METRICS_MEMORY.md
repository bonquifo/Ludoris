# Metrics, timeline and memory analysis

Requirement A1. Deterministic post-session calculation. Do not run expensive analysis in the capture hot path. Every result contains algorithm version, source domain, window, count, excluded counts and quality.

## Frame statistics

Select one verified PID/creation + swapchain/render stream, one frame domain and a contiguous gameplay selection. Keep application-present intervals separate from actually displayed frame intervals and classified generated frames. If domain unavailable, no result for that domain. Frame-generation enabled/unknown is part of the comparison key. Report dropped presents separately rather than erasing their existence. If display interval includes a dropped/repeated frame, describe domain semantics precisely. Warmup/loading/menus are included in the full session unless player explicitly selects/excludes time regions; retain full summary and compare same selected scenario. Do not filter genuine slow frames as outliers.

Validate finite, positive intervals, deduplicate using provider identity, source sequence/present identifier and stream; avoid dropping legitimate equal intervals. Exclude invalid, missing, cross-gap intervals and first interval if incomplete. Never join across process restart or missing trace segment. Frame-time duration for each retained interval is d_ms > 0. Use:

- n = eligible valid intervals; active seconds = sum(d_ms)/1000.
- Avg FPS = 1000*n/sum(d_ms). Do not average instantaneous reciprocal FPS.
- P50/P95/P99/P99.9 in milliseconds using nearest rank sorted ascending (index ceil(p*n)-1 where p in (0,1]).
- 1% low = 1000/P99; 0.1% low = 1000/P99.9. Explicitly label this percentile-reciprocal convention everywhere, because other tools average slowest frames instead. Treat n < 100 or n < 1000 respectively as insufficient for meaningful tail resolution.
- Target budget = 1000/targetFPS. Report fraction of frames exceeding it, time fraction above budget, count and duration. Target is a goal, never an assumed cap. Report min/max frame time and valid coverage (sum eligible interval time / selected segment duration, clamped and flagged if inconsistent).
- Do not infer gameplay steadiness from FPS alone. Provide time-series and histogram. Show raw values or min/max-preserving downsample, not smoothing away spikes. Use buckets sized for viewport; return min, max, mean and count with gap flags.

Example fixture d = [10, 20, 20, 50] ms gives 40 FPS, P50=20 ms and P99=50 ms mathematically, but 1% low displayed Unknown under minimum count. Add deterministic >=1000-frame fixture with sorted known ranks. Test zero, NaN, infinity, negative, duplicate, lost, out-of-order, long real spikes, multiple streams, display drops and generated frames.

### Hitch events

Initial configurable detector: d >= max(1.5*targetBudget, 2*local median, 25 ms) and above local median plus robust dispersion (e.g. 3*MAD; use an epsilon floor). Use median of neighboring valid frames within about 1s excluding current; if insufficient samples use target budget and mark low context. Preserve single-frame hitches and merge contiguous spikes/closely spaced events within a documented 100 ms gap into one event. Store peak, start/end, excess duration, local baseline, detector version and evidence. Keep target misses distinct from rare hitches. No claim all slow frames are user-perceptible. Use timeline windows from the same session; for a different retest show it explicitly with route markers.

## Memory analysis

Separate capacity, usage, pressure, churn, latency/bandwidth and causality:

- Working set = process resident pages (includes shared resident pages), private committed bytes = process private commit. They differ. Sample process and system separately. Calculate deltas, peaks, p50/p95 and slope over comparable windows, retaining sample coverage. Do not treat cached/free RAM alone as pressure.
- System available bytes and commit headroom, page-fault counts and verified hard-fault events. Soft faults do not imply disk; process page-fault counters generally mix soft/hard. Use validated ETW hard-fault source if available and associate only with verified target/window. Commit pressure and physical pressure are distinct.
- GPU device total/used/free vs per-process dedicated/shared usage and per-process budget/residency if backed by a real external source. WDDM accounting differences; allocation vs resident memory different, and many games reserve/caché memory intentionally. Never call process-specific DXGI budget in Ludoris and label it as game budget.
- Allocation and release event counts/size/lifetimes only if an authorized compatible detailed trace actually supplies them. Aggregate outstanding bytes by verified allocation identity, accounting for missed frees and trace start after existing allocations. If lost records/unknown initial state, report observed growth/incomplete coverage, not total heap or definitive leak. No heap instrumentation/injection.
- Repeated comparable route/idle phases may indicate retained memory growth. Require several comparable phases with growth exceeding instrument noise and no plateau, verified coverage, and report caching as an alternative. A single rising sample plot cannot establish leak. Do not assert fragmentation without appropriate allocator-specific evidence.
- Memory bandwidth/cache/latency and GPU memory transfers are optional validated hardware or ETW counters when available. Scope/time window/units and availability mandatory. High RAM usage, VRAM allocation or PCIe throughput alone do not establish bandwidth bottleneck.
- File reads: process I/O bytes may be cache hits or non-file operations. For asset-streaming hypotheses require attributable file/physical I/O and latency/queue/wait evidence, not a high MB/s number alone. Persist only redacted path category/extensions if useful. Never store raw game assets.

Correlate all metrics by overlapping windows. Use frame hitches plus immediate before/after signal windows; coarse 1s sensor samples can support longer-window trends only. Unavailable counter -> no claim based on it. Provide details with evidence IDs, units and scope for every chart. Retain enough normalized data to reconstruct charts offline with selected windows. Comparisons and estimates depend on these metrics and must use the same domain/version.
