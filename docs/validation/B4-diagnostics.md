# B4.4-B4.8: sensor analysis, windows, rules, services and CLI

## What exists
- `src/analysis/sensors`: stored channels and per-window statistics (delta, min, peak, mean, p50, p95, Theil-Sen slope,
  coverage). A sample without status `ok` has no value and only lowers coverage.
- `src/analysis/windows`: 5 s windows (at least 60 eligible frames and 90 % coverage, else not evaluable) with the
  readings of each window, and the signals observed around each hitch.
- `src/analysis/rules`: D01-D12 as pure functions, `ludoris.rules_config/1.0` thresholds, `rules/1.0.0`.
- `src/analysis/services`: `DiagnosticService` (analyze, findings, explain, retests, evidence) and `SessionService`
  (timeline, delete).
- CLI: `sessions analyze|metrics|timeline|findings|explain|evidence|delete`.

Analysis is offline and deterministic: finding and evidence ids are derived from the session, rule and rules version,
and re-running replaces the earlier result.

## Interpretation choices
- Primary domain for the rules: `app_frame` (it carries GPU and CPU busy time), else `app_present`, else `displayed`.
- D01 and D02 top out at `possible` from one run; `likely` needs a matched retest (comparison, B5).
- A cap that was not declared is inferred only when more than 90 % of intervals sit within 3 % of a common frame period
  with GPU headroom. It is reported as `possible_cap` and those windows are excluded from D01 and D02.
- "Other GPU use" (D01, D12) is NVML device utilization minus the game's 3D and compute engine share. These are two
  different driver measures, so it is only used with a 20-point threshold.
- D05 can only report low video-memory headroom; no residency or eviction source exists. D08 is always unavailable.
- D09 compares four consecutive quarters of the recording; they are not verified to be the same route.
- Static graphics evidence of the same build is listed next to the result and never used to decide a finding.

## Evidence
- Cross-check: in the capped real run the stored metrics agree (verdict `agree`) with the same run's raw PresentMon CSV
  parsed by the independent external-log reader.
- Synthetic fixtures (`tests/diagnostics`): positive, negative and missing-data cases for the rules plus the
  counterexamples (capped run is never D01; other GPU work lowers D01; no "main thread"; video memory never becomes
  "pressure"; a session without frames never yields a finding); persistence, idempotence and deletion.
- Real captures of the self-owned renderer on the development host (RTX 5090, `diagnostics_capture_real_test.cpp`):

| Renderer regime | Session class | Triggered |
|---|---|---|
| `--gpu-load 150000`, uncapped | `gpu_limited` | D01 |
| `--cpu-work-ms 23`, uncapped | `cpu_side` | D02 |
| `--cap-fps 60 --hitch 10:120,16:300` | `capped` | D11 (`possible_cap`), D06 (`storage_stall_unconfirmed`, inconclusive) |

  The injected stalls appear as hitch events within one frame of the renderer's ground-truth times, and re-analysing the
  reopened database gives byte-identical output.

## Note on the displayed domain
In one set of full runs the renderer's ground-truth test saw only about 100 of 700 presents reach the screen, probably
because the window was covered or not shown (not confirmed afterwards). The test now compares the `displayed` rows with the
presents PresentMon reports as shown, and checks that every present has an outcome. On a live game, `displayed` statistics
describe only what reached the screen; `app_frame` is unaffected.

## Not validated
- D03, D06 (detailed) and D07 on real detailed traces: they need the elevated kernel trace; only fixtures cover them.
- D04, D05, D09 and D10 have never triggered on real data (the host did not reach those conditions).
- Thresholds are initial heuristics, not calibrated against real games.
