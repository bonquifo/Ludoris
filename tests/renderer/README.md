# ludoris-test-renderer

A self-owned, windowed D3D11 program that the **test harness** launches as the "game" for capture tests
(PresentMon, NVML and PDH observe it; its own ground-truth CSV is the reference). It is test infrastructure:
it lives only under `tests\`, is never part of production `src\` and is never shipped. Ludoris itself never
launches it.

- D3D11, DXGI flip model (`FLIP_DISCARD`), windowed only, window shown with `SW_SHOWNOACTIVATE`, no exclusive
  fullscreen (`MakeWindowAssociation` blocks Alt+Enter). `Esc` or the window close button exits cleanly.
- Original procedural scene (3000 instanced quads + 1500 rings generated in the vertex shader), drawn offscreen
  at `--render-scale`, then blitted to the swap chain. `--gpu-load N` adds a fullscreen pixel-shader ALU loop.
- HLSL (`shaders\scene.hlsl`) is compiled at **build time** with `fxc` (SM 5.0, found from the Windows SDK next
  to `rc.exe`; configure fails with a clear message if it is missing) and embedded as bytecode.
- Console-subsystem executable: stdout/stderr work through pipes. Launch it with `CREATE_NO_WINDOW` from a harness.

Targets (CMake, in `tests\renderer\`):
`ludoris_renderer_core` (static lib: parsing, limits, frame-limiter math, ground-truth writer; no D3D),
`ludoris-test-renderer` (the exe, in `bin\`), `ludoris_renderer_tests` (label `renderer`),
`ludoris_renderer_real_tests` (label `renderer_real`, launches the exe; needs a desktop session and a GPU).

```
powershell -File tools\build.ps1 -Preset x64-release
ctest --test-dir out\build\x64-release -L "^renderer$"        # unit
ctest --test-dir out\build\x64-release -L "^renderer_real$"   # real smoke (about 1 minute)
```

## Startup line and exit codes

On stdout, exactly one JSON line, flushed immediately, printed right before the first frame (after the window,
device, swap chain and I/O fixture exist). `startQpc` is time zero for every `t_s` and for `--duration-s`.

```json
{"schema":"ludoris.renderer/1.0","pid":1234,"adapter":{"name":"...","vendorId":4318,"deviceId":11141,"luid":"00000000000156a2","index":0},"width":1280,"height":720,"qpcFrequency":10000000,"startQpc":2423875153883}
```

`luid` is 16 lower-case hex digits (`(HighPart << 32) | LowPart`); `index` is the `EnumAdapters1` index.
Exit codes: `0` ok (also `--help`, `--list-adapters`, `--print-adapter-only`), `2` invalid usage (message on
stderr, nothing on stdout), `3` runtime failure (no such adapter, device/window/file error).
`--list-adapters` prints `{"schema":"ludoris.renderer_adapters/1.0","defaultIndex":N,"adapters":[...]}` (each adapter
also has `software` and `dedicatedVideoMemory`) and exits. `--print-adapter-only` creates the device, prints the
startup line and exits without a window.

## Options and limits

Numbers outside a range are **clamped** (a `note: ... clamped` line goes to stderr); malformed or unknown options exit 2.

| Option | Meaning | Range / default |
|---|---|---|
| `--adapter-luid <hex>` / `--adapter-index <n>` | explicit adapter (mutually exclusive) | index 0-63 |
| `--adapter-vendor nvidia\|amd\|any` | vendor filter (also combinable with the two above) | `any` = DXGI high-performance order, never the software adapter |
| `--width`, `--height` | window client size | 64-7680 x 64-4320, 1280x720 |
| `--borderless` | a title-less topmost window covering the primary monitor, sized to it (overrides `--width`/`--height`); Esc only works after you click it | off |
| `--render-scale` | offscreen size factor, then blit | 0.25-2.0, 1.0 |
| `--present-interval 0\|1` | sync interval (0 uses `ALLOW_TEARING` when supported); note: on the development host `Present` did not block at vsync in windowed flip mode (presents ran at thousands per second even with 1), so use `--cap-fps` for pacing | 0 |
| `--cap-fps <f>` | frame limiter on a high-resolution waitable timer (deadline-anchored, no spinning) | 0 (off) or 1-1000 |
| `--duration-s` | run length; the renderer exits by itself | 0.5-1800, 10 |
| `--seed` | scene and fixture-content seed | uint64, 1 |
| `--gpu-load <N>` | ALU-loop iterations per pixel (split into draws so none runs long) | 0-1,000,000 |
| `--cpu-work-ms <m>` | QPC-timed busy work on the main thread, every frame | 0-1000 |
| `--worker-threads <k> --worker-load-ms <m>` | k threads each burning m ms out of every 20 ms | 0-64, 0-20 |
| `--io-dir <dir> --io-burst "<t_s>:<MB>,..."` | fixture file sized to the largest burst; unbuffered sector-aligned 1 MiB reads at each time | MB 1-512, at most 64 bursts |
| `--hitch "<t_s>:<ms>,..."` | main-thread busy-spin before that frame's present | ms 1-2000, at most 128 |
| `--alloc churn:<MBps>`, `retain:<MB_per_min>:<cap_MB>` or `arena:<reserve_MB>:<commit_MB_per_s>` | allocate+touch+free at a rate; grow resident memory up to a cap; or reserve once and commit in steps (committed memory stops at 1024 MB) | churn 1-2048 MB/s; retain 1-4096 MB/min, cap 1-1024 MB; arena reserve 1-4096 MB, commit 1-1024 MB/s |
| `--thread-names` | name the threads: `ludoris-main`, `ludoris-worker-<n>`, `ludoris-io`, `ludoris-alloc`, `ludoris-wake` | off |
| `--wake-chain` | the main thread wakes `ludoris-wake` once every frame | off |
| `--load-dll <t_s>` | loads `ludoris-test-plugin.dll` (built beside the renderer) at that time; ground-truth marker `dll_loaded:<name>` | 0-1800 |
| `--runtime-shaders <n>@<t_s>` | compiles n new pixel shaders with `D3DCompile` at that time and draws each once, so the driver stores them; marker `runtime_shaders:<n>` | n 1-512 |
| `--scenario <file or inline json>` | phases, see below | at most 64 phases |
| `--ground-truth <csv>` | ground-truth log | |

`--io-dir` must be an existing directory. The fixture `ludoris-renderer-io-<pid>.bin` is created at start and opened
with `FILE_FLAG_DELETE_ON_CLOSE`, so it is removed on normal exit, on Esc/close, and even when the process is killed.

## Ground truth CSV

`frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker`, one row per frame, QPC ticks
(`qpcFrequency` from the startup line). Written to a buffer and flushed about once a second and at exit.

- `cpu_work_ms`: measured main-thread busy time of that frame (`--cpu-work-ms` plus any hitch spin); `0.000` when none.
- `phase`: scenario phase name, `main` without a scenario.
- `marker`: `;`-separated events on that frame: `hitch:<ms>`, `io_start:<MB>MB@<qpc>`, `io_end:<MB>MB@<qpc>`
  (the `@<qpc>` is the exact QPC of the I/O thread event; the row is the first frame that observed it).

## Scenario schema `ludoris.renderer_scenario/1.0`

```json
{
  "schema": "ludoris.renderer_scenario/1.0",
  "phases": [
    {"name": "warm", "duration_s": 5, "cap_fps": 60},
    {"name": "load", "duration_s": 10, "cap_fps": 0, "gpu_load": 20000, "cpu_work_ms": 2,
     "worker_threads": 2, "worker_load_ms": 10, "present_interval": 0, "render_scale": 1.0,
     "alloc": "churn:100",
     "hitches": [{"t_s": 3.0, "ms": 50}],
     "io_bursts": [{"t_s": 1.0, "mb": 64}]}
  ]
}
```

- `duration_s` is required (0.1-1800). `name` is optional (`phase<N>`), 1-32 chars of `[A-Za-z0-9_.-]`.
- Every other phase field is optional and **overrides** the command-line value for that phase; unspecified fields
  keep the command-line value (so `--cpu-work-ms 4` applies to every phase that does not set `cpu_work_ms`).
  Same ranges as the CLI table; unknown keys and wrong types are errors (exit 2).
- `hitches[].t_s` and `io_bursts[].t_s` are **relative to the phase start**. Hitches/bursts given on the command line
  are absolute (seconds after `startQpc`). Bursts anywhere still need `--io-dir`.
- The run lasts the sum of the phase durations (max 1800 s), shortened by `--duration-s` when that is given.
- The value of `--scenario` is a file path, or inline JSON when it starts with `{`.

## Recipes for capture tests

Always add `--ground-truth <csv>` (and `--duration-s`, or the renderer runs 10 s). Launch with a job object (kill on close).

| Run | Arguments |
|---|---|
| Uncapped | `--duration-s 20` |
| 60 fps capped | `--duration-s 20 --cap-fps 60` |
| GPU load (about 2.7 ms extra per frame on the RTX 5090 at 720p per 20000) | `--duration-s 20 --cap-fps 60 --gpu-load 40000` |
| CPU work (8 ms of every frame) | `--duration-s 20 --cap-fps 60 --cpu-work-ms 8` |
| Per-thread CPU | `--duration-s 20 --cap-fps 60 --worker-threads 3 --worker-load-ms 10` |
| AMD iGPU | `--duration-s 20 --cap-fps 60 --adapter-vendor amd` (a LUID-exact form: `--adapter-luid <hex from --list-adapters>`) |
| RTX 5090 | `--duration-s 20 --cap-fps 60 --adapter-vendor nvidia` |
| I/O burst at 5 s and 12 s | `--duration-s 20 --cap-fps 60 --io-dir <tmp> --io-burst "5:128,12:256"` |
| Hitches at 4 s (80 ms) and 9 s (40 ms) | `--duration-s 20 --cap-fps 60 --hitch "4:80,9:40"` |
| Memory growth | `--duration-s 30 --alloc retain:600:400` |

Measured on the development host (RTX 5090 + AMD iGPU, Release): a 4 s `--cap-fps 60` run yields 241 frames with a
median `qpc_before_present` interval of about 16.55 ms (target 16.667 ms; per-interval jitter of +-0.5 ms from the
timer, no drift because deadlines are anchored). 30/144/240 fps caps give 121/577/961 frames in 4 s.
