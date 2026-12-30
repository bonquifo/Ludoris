# B5.8 capture overhead

Measured 2026-12-23 on the reference host (Ryzen 9 9950X, RTX 5090, driver 621.47, Windows 11 build 26300),
non-elevated, Release build, with `tools\overhead.ps1`. The load is the self-owned test renderer at 1280x720, fixed
seed, uncapped, about 190 FPS. It is a light synthetic scene, not a game.

## Lightweight capture: paired off/on
Five pairs, each segment 20 s warmup and 90 s steady, order seeded so two pairs start with capture on. Frame rates for
both halves come from the renderer's own log only. The script makes the same process query once a second in both halves.

| Pair | Average FPS off / on | 1% low off / on | Change in average | Change in 1% low |
|---|---|---|---|---|
| 1 (on first) | 196.2 / 198.2 | 177.3 / 180.1 | +1.1 % | +1.6 % |
| 2 | 197.1 / 197.2 | 175.0 / 167.9 | +0.0 % | -4.1 % |
| 3 | 197.2 / 192.4 | 181.8 / 172.3 | -2.4 % | -5.3 % |
| 4 | 190.7 / 189.4 | 165.3 / 162.9 | -0.7 % | -1.5 % |
| 5 (on first) | 183.4 / 178.9 | 161.3 / 157.2 | -2.4 % | -2.5 % |
| **Median** | | | **-0.7 %** | **-2.5 %** |

Hitches: 1 with capture off, 0 with capture on.

| Collector (`ludoris-cli`, PresentMon and their console host) | Measured | TESTING.md goal |
|---|---|---|
| Median change in average FPS | -0.7 % | loss of 2 % or less |
| Median change in 1% low | -2.5 % | loss of 5 % or less |
| CPU | 0.009 to 0.012 logical cores | under 0.15 |
| Peak working set | 74 MiB | 150 MiB or less |
| Bytes written by these processes | 5.1 to 5.9 MiB per minute | none set |

**Reading:** every goal is met on the medians. The exact frame-rate cost is **inconclusive**: the capture-off segments
alone varied by 7.0 % (183.4 to 197.2 FPS) and drifted downward over the run, which is larger than any difference
measured. Two pairs exceed the average-FPS goal and one exceeds the 1% low goal; five pairs cannot separate that from
the drift. Loss counts were not reported by PresentMon (recorded as unknown, not zero).

## 30-minute capture
| Item | Result |
|---|---|
| Duration, frames in the renderer log | 1790 s, 344,168 (first 5 s excluded) |
| Average FPS, renderer log / Ludoris analysis | 192.9 / 192.8 |
| Working set | 70.5 MiB at the start, 74.6 MiB after about 6 minutes, 75.8 MiB at the end; peak 76.8 MiB |
| CPU | 0.010 logical cores |
| Database after the session | 80 MiB (about 2.7 MiB per minute of play) |
| Left behind | no staging files, no processes; `maintenance check` reports no issues |
| `sessions analyze` / `timeline` / HTML export | about 1 s each, peak 80 MiB |
| CSV export | 2.5 s, 64 MiB of frames and 7.6 MiB of sensor rows |

Working set rose by about 1.2 MiB over the last 24 minutes. That is bounded for a 30-minute session; longer sessions
were not measured. Storage grows with play time: at this frame rate an hour is about 160 MiB, and higher frame rates
will use more.

## Again with PC Latency and hybrid present tracking (2026-12-30)
Both PresentMon options are on by default since WP6 of the game page plan. Same script, five pairs, about 198 FPS.

| Median of five pairs | Result |
|---|---|
| Change in average FPS | 0.0 % |
| Change in 1% low | +2.4 % (pairs from -4.9 % to +9.2 %, which is run-to-run noise) |
| Collector CPU | 0.010 to 0.013 logical cores |
| Peak working set | 80 MiB |
| Written | 6.4 MiB per minute |

The options' own cost was not measured separately. The test renderer reports no PC Latency events, so a game that does
may cost slightly more. The monitor was switched off during this run.

## Detailed tracing: not measured
Without elevation, Windows refuses the Kernel-File, Kernel-Disk and Kernel-Process providers ("Access is denied") and
the kernel tiers are not attempted. The session receives no events, so timing it would only measure an empty trace
session. Measuring it needs an elevated run, which has not been done. The same applies to what `--detailed` collects for
a normal user: nothing beyond the lightweight capture, recorded as denied.

## Idle
With "Watch for game launches" on (added later on 2026-12-23), the desktop app used 0.62 % of one core while only
watching (one 20 s sample, `tools\ui-lifecycle.ps1 -Watch`). With the setting off, which is the default, its timer does
not run.

`ludoris-cli doctor --idle-check` reports no active capture. Ludoris has no background service; watcher and sampler
threads exist only inside an armed capture.

## Limits of this measurement
- One synthetic load on one machine. A game that is CPU-limited may respond differently.
- CPU figures cover the collector processes. Work done by Windows ETW inside the kernel is not attributed to them, so
  its cost shows only in the frame-rate comparison.
