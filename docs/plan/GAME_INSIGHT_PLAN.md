# Plan: learn how every game works, from the outside

Prepared 2026-12-28 in a planning session (Opus 5.5) for an implementing session (Sonnet). Nothing in this plan is
implemented yet. Progress goes in `IMPLEMENTATION_STATUS.md`, not here.

**Goal.** For every game a player adds or records, Ludoris builds a picture of how the game works: graphics, processor
and threads, memory, loading, frame pacing and display, and the libraries it uses. Ludoris gets this from what Windows,
the graphics driver and the game's own files show, **without touching the running game**. Each item is an estimate with
a confidence and its sources. An item that cannot be learned says why, and names the step that would answer it: a
setting to point Ludoris to, a recording with more rights, or a guided experiment.

**Why now.** In a live test by the user, the recording measured far more frames drawn than frames that
reached the screen. Ludoris had measured this but did not show it, and a fixed list of refresh rates hid it from the
frame cap check. A refresh-rate entry in the game's own settings file was the likely cause. The same test showed that
for a game whose code is encrypted on disk, Deeper analysis has little to work with, while the program file's readable
text and the recording still say a lot. This plan turns both lessons into features that work for every game.

**Authority.** The user's decisions in §2, then `CLAUDE.md`, the spec, `MASTER_PLAN.md`, `GAME_ANALYSIS_PLAN.md`, then
this plan. All standing rules still apply: at most two subagents, no elevation, never launch, inspect or capture a real
game, no personal paths in the repo, `check-placeholders` and `check-publish` before every push, one commit and push per
work package. No result from a real game is ever committed.

---

## 1. What the player gets

| Question about the game | Today | After this plan | Needs Ludoris started as administrator |
|---|---|---|---|
| How many frames reach the screen | Measured, never shown | Shown beside frames drawn, with a check when far fewer are shown | No |
| Window mode, VSync, variable refresh | Asked of the player, usually "unknown" | Estimated from how frames are presented and shown | No |
| Frame cap and where it is set | Fixed list of 12 rates | Any rate, and whether it comes from the game, the driver or the screen | No |
| Display mode while playing | Recorded once, before the game starts | Recorded through the recording | No |
| Is one thread maxed out | Only in an elevated detailed run | Every recording, once a second | No |
| Thread design (main thread, workers, named roles) | Nothing | Thread count, names and load over time | No (names); start module needs it |
| Memory style (reserved up front, grows, reused) | Growth check only | Reserve vs use, steps vs steady growth, reuse across repeated runs | No; allocation sizes and churn need it |
| Graphics technology and libraries | Imports and file names | Also names found in the program file's readable data | No |
| Code encrypted in the file | Not detected; Ghidra runs anyway | Detected, explained, Ghidra skipped with the reason | No |
| Game, Windows and driver settings that limit frames | Nothing | Read-only snapshot with each recording | No |
| DirectX 11 or 12, other programs' code inside the game | Nothing | From the libraries the game loads | Yes |
| Where processor time goes | Nothing | Share by library; hot code areas in the game; named functions for IL2CPP games | Yes |
| Shader compilation during play | Always "cannot be checked" (D-3) | Driver shader cache growth; the game's own cache writes with more rights | Partly |
| GPU memory paging | Aggregate memory only | Paging events, if the driver provider can be opened (probe) | Probe decides |
| Anything still unknown | Silent | Says why, and offers the experiment that would answer it | No |

What stays true:
- These are estimates about behaviour, not readings of the game's code. Wording says "seems to", "can", "shows".
- No estimate changes a measured number, a finding's evidence, a comparison or an estimate of frame rate.
- Ludoris never elevates. Features that need more rights say so on screen; the player decides whether to start
  Ludoris as administrator.

---

## 2. Decisions

### Settled by the user (2026-12-28)
1. Build outside-in estimates of a game's internals (memory, threads, graphics, loading and more) **for every game**.
2. When access rules hide something, work with what can be measured, or find other ways to determine it.
3. Do not read the running game's memory, even read-only. (Asked 2026-12-27; the user accepted working from the outside.)
4. Include the earlier offers: show frames reaching the screen with a warning, and a recording limit of up to 2 hours.
5. Plan first, with anything else that uncovers more or adds value; another session implements.

### Answered by the user (2026-12-28). Q1 to Q4 are referred to by number in the WPs.
- **Q1. Settings files: yes.** Read the game's own settings file, read-only, from known engine locations and a small
  table of known games, and from a file the player chooses. Store only recognized keys.
- **Q2. Threads: yes, except anti-cheat games.** Every recording opens the game's threads with the lowest query right
  for names and CPU time. On by default; skipped automatically when the inspection found anti-cheat evidence; a
  preference turns it off.
- **Q3. Shader compilation: yes.** Use driver shader-cache growth (no admin) and the game's own cache writes (admin) as
  evidence for D08.
- **Q4. NVIDIA profile: yes, read-only.** Read the driver's settings for the game through NVAPI, after a licence check.
  Never create or change a profile.

### Rule changes these decisions make
Recorded in `MASTER_PLAN.md` §3.3:
- **D-11 (Q1):** Ludoris reads a game's settings file from known engine locations or one the player chooses. It stores
  only recognized keys and their values, never the file. This widens the spec's "selected EXE or install folder" for
  settings only.
- **D-12 (Q3):** D08 becomes evaluable at "Possible" confidence from driver shader-cache activity, replacing D-3.
- Q2 and Q4 are within the spec ("minimal query rights", "NVAPI read-only after SDK validation and licence review"). They
  were asked because of anti-cheat and licence risk, not because they break a rule.

### Design choices already made; do not reopen without new evidence
| Choice | Reason |
|---|---|
| Estimates are computed when shown, from stored facts; nothing derived is stored | Same as `code_explain`: better rules reach old recordings, no migration for wording |
| Facts are stored per recording and per inspection; traits merge all recordings of one build | More recordings raise confidence; a new build starts fresh |
| Confidence uses the spec's categories: Observed, Likely, Possible, Unknown | DIAGNOSTICS.md "Confidence and report design"; no numeric probability |
| Settings, module and thread names are sanitized and stored as recognized items, never whole files or paths | Privacy, and the spec's "no strings dump" |
| Signature scan stores rule ids and counts only, never surrounding text | STATIC_ANALYSIS.md: "recognized file types, not copyrighted contents" |
| VirtualQueryEx, module lists through memory reads, Toolhelp module snapshots and ETW stack walks stay out | Each reads the game's memory or needs stronger rights than "query limited" (§8) |

---

## 3. What was checked on this machine (2026-12-24 to 2026-12-28)

**Frame data already received but dropped.** Ludoris's PresentMon argument vector produces 29 columns. `field_map.h`
keeps 17. Not kept: `SyncInterval`, `PresentFlags`, `AllowsTearing`, `PresentMode`, `MsInPresentAPI`,
`MsRenderPresentLatency`, `CPUStartQPC`, `MsGPULatency`, `MsGPUTime`, `MsAnimationError`, `AnimationTime`, `MsFlipDelay`.
`PresentRuntime` is read only for stream selection. `MsUntilDisplayed` is used only to find frames not shown.

**Frames shown.** The `displayed` domain is computed and stored for every recording (`session_streams.domain`), and
`sessions metrics` prints it. No desktop screen shows it.

**Frame cap check.** `kCommonRates` in `src/analysis/windows/window_features.cpp` lists 30, 60, 72, 75, 90, 100, 120,
144, 165, 180, 240 and 360. A cap at any other rate is not found, and D11 looks only at the drawn frames, never at the
frames shown.

**Display.** The hardware snapshot records the refresh rate when recording is armed (`win32.QueryDisplayConfig`). A
game that changes the display mode while running is not seen.

**Conditions.** `TestConditions` has `ValueSource::Detected`, but nothing fills it. In real recordings every field was
"unknown".

**Detailed trace rights** (`docs/validation/B3-real-capture.md`). Without elevation, and with Performance Log Users, only
`Microsoft-Windows-Kernel-Memory` can be enabled. Kernel flags (Tier K) need Administrator, CPU sampling (Tier P) needs
`SeSystemProfilePrivilege`. Current Tier K flags: `CSWITCH`, `DISPATCHER`, `THREAD`, `PROCESS`, `DISK_IO(_INIT)`,
`FILE_IO(_INIT)`, `MEMORY_HARD_FAULTS`. Not used: `IMAGE_LOAD`, `VIRTUAL_ALLOC`.

**Process access.** Ludoris opens the game only with `PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE`.
`ludoris-cli doctor` already uses `OpenThread(THREAD_QUERY_LIMITED_INFORMATION)` and `GetThreadDescription`, but only
for Ludoris's own process.

**A protected native game's program file**, read once at the user's request (read-only, game closed):
- The executable section is uniformly random in every 64 KiB chunk and the import table names one DLL with
  one function. The code is encrypted on disk and unpacked by a loader at start.
- The read-only data section is ordinary, not encrypted. It holds readable graphics API names (D3D11 and D3D12 device
  creation, root signatures, pipeline states), the game's video setting names, C++ class names of known middleware
  (audio, particles, facial animation, scripting), and thousands of class names that reveal design (per-type
  allocators, worker thread pools).
- The function table (`.pdata`) is readable.
- Exports include the driver hints `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance`.
So a signature scan of readable sections works where Ghidra cannot. (The game, its file and the values are not recorded
in the repo.)

**Test renderer** (`tests/renderer/README.md`) already has: worker threads with load, main-thread work, hitches,
allocation churn and retention, I/O bursts, borderless window, present interval, frame cap, scenarios. It has no thread
names, no D3D12, no runtime shader compilation, no reserve-then-commit memory and no late DLL load.

**Not tested; treat as unknown until measured:** cost of per-thread sampling on a game with hundreds of threads; whether
`Microsoft-Windows-DxgKrnl` paging keywords open without elevation; whether any D3D11 or D3D12 provider reports pipeline
creation; DB and spool growth from the extra frame columns; NVAPI behaviour on this driver.

---

## 4. How it fits together

```
 Normal recording (no admin)        Detailed recording (admin)         Files (game closed)        Snapshots
 PresentMon + kept columns          ETW Tier K: image loads,            signature scan              game settings (Q1)
 sensors 1 Hz + threads (Q2),       VirtualAlloc, thread names,          section randomness          Windows graphics settings
   per-core CPU, virtual bytes      wake-ups, file categories           folder technology files     NVIDIA profile (Q4)
 display mode sampler               Tier P: CPU samples by module        (existing rules)            display mode
 shader cache size (Q3)             DxgKrnl paging (if the probe passes)
          \                                   |                                |                        /
                     facts: stored with the session (session_facts, sensor channels) or the inspection (evidence)
                                                          |
                                 estimators: pure functions, versioned "traits/1.0.0" (src/analysis/traits)
                                                          |
                                   GameTraits for one build, merged across its recordings and inspections
                                                          |
        "How this game works" on the profile · a block in the session report · `games traits` · fixed-text explanations
                                                          |
                                guided experiments ("Find out") for unknown or weak items, verified by snapshots
```

Rules D01–D12 keep their role. New rules D13–D15 are added (§5). Rules may read the new facts as corroboration; traits
may cite findings. Neither changes metrics.

---

## 5. Work packages

Do them in this order. Each ends with: tests pass in Debug and Release (ASan too for WP2, WP3 and WP5), both check
scripts OK, the status file updated with real numbers, commit, push.

### WP1. Use what PresentMon already reports (no new access)
**Store the dropped columns.**
- `field_map`: map `SyncInterval`, `PresentFlags`, `AllowsTearing`, `PresentMode`, `MsInPresentAPI`,
  `MsRenderPresentLatency`, `MsGPULatency`, `MsGPUTime`, `MsAnimationError`, `MsFlipDelay`. Keep `MsUntilDisplayed`.
  Keep layout detection as is: columns that a layout lacks stay `kNoColumn`.
- Per frame (nullable `REAL` columns added to `frame_intervals` in migration 0003): `ms_in_present_api`,
  `ms_until_displayed`, `ms_gpu_latency`, `ms_gpu_time`, `ms_animation_error`. NA stays null, never 0.
- Per stream, as runs (new table `stream_present_modes`: stream, first seq, last seq, `present_mode`, `sync_interval`,
  `allows_tearing`, `present_flags`). They rarely change, so runs keep the database small.
- Spool record and replay paths carry the new fields. Measure DB and spool growth on a 30-minute renderer run at 200 FPS
  and record it. If the default 256 MiB spool would overflow at 240 FPS for 2 hours, raise the default and say so.

**Show frames shown.**
- Report: "Frames shown on screen" beside "Frames drawn", with average and 1% low of the `displayed` domain, and the
  share drawn but never shown. Library and drawer: frames drawn stays the headline number; frames shown appears next to it
  when they differ by more than 10 %.
- Optional readout: a preference to show frames shown instead of, or beside, frames drawn.
- CLI `sessions show` and report export already carry the domain; add the share.

**New rule D13 "The screen shows fewer frames than the game draws".**
- Triggers when, in at least `minRuleShare` of windows, displayed FPS is below 0.75 × drawn FPS and the displayed
  intervals cluster at one rate.
- Evidence: both rates, the cluster rate, the window mode and VSync estimates, and the display mode during the recording.
- Plain text explains that the game drew more frames than the screen updated, that the extra frames are not seen in full,
  and that the usual causes are a refresh rate set in the game, VSync, or the window mode. Mitigation: check those
  settings. Alternatives: a capture or overlay program, a screen that runs below its maximum, frame generation.
- Not triggered when frame generation is on or unknown and drawn includes generated presents (D-6 label).

**Frame cap check D11 for any rate.**
- Replace the fixed list with a search for a dominant interval: the histogram mode of window frame times with at least
  `pacingClusterShare` of frames within `capTolerance`, and GPU headroom as now. Report the rate found.
- Also run the check on the `displayed` domain: shown frames locked to the refresh interval or a whole multiple is a
  display limit (D13 or VSync), not a game cap.
- Keep `kCommonRates` only to name the rate ("60, a common setting").

**Display mode during the recording.**
- New sampler in `capture`: `QueryDisplayConfig` for the display under the game's main window (`MonitorFromWindow`; the
  window is found as `desktop_windows.cpp` does) at start, every 10 s and when the mode changes. Store refresh (exact
  rational), resolution, HDR and the monitor's maximum refresh as session facts.
- Fill `TestConditions.displayRefreshHz` as `Detected` when the player left it unknown.

**Estimates from presentation (facts for WP6):**
- Window mode from `PresentMode`: `Hardware: Legacy Flip` = exclusive full screen; `Hardware: Independent Flip` or
  `Hardware Composed: Independent Flip` = full screen through the compositor's fast path; `Composed: Flip` and the rest =
  windowed through the compositor.
- VSync from `SyncInterval` (0 = off) and whether shown intervals sit on refresh multiples.
- Variable refresh: shown intervals spread continuously instead of sitting on refresh multiples, with tearing allowed
  or independent flip. "Likely" only when both agree.
- Frames queued: `MsGPULatency` relative to the frame time estimates how far the CPU runs ahead of the GPU.
  `MsInPresentAPI` shows the game waiting inside Present (back-pressure from the GPU or the screen).
- Time to screen: `MsUntilDisplayed` and `MsRenderPresentLatency` give how long a finished frame waits to be shown.
  Never call this input latency (input tracking stays off).
- Smoothness: `MsAnimationError`, only when the column holds numbers in this recording.

**Recording limit.** Preferences gets a "Longest recording" control for `capture.record_limit_s` (1 minute to 2 hours,
existing range 60–7200). The capture page shows the limit in force.

**Upstream check.** Read the PresentMon releases after 2.6.1 for a fix of issue #758 (frame-type tracking). Record the
finding in the status file; adopting a new version is a separate decision.

**Tests.**
- Field map and normalizer: every new column, NA, blank, out-of-range, the three layouts.
- Migration 0003 on a copy of a 0002 database; old recordings read with the new columns null.
- D13 positive on a real renderer run: `--present-interval 0`, no cap, windowed, so the game draws far more frames than
  the screen shows. D13 negative: `--cap-fps` below the refresh rate.
- D11 with caps at 50, 117 and 200 in replay fixtures; the displayed-domain case.
- Display sampler with a scripted display source (mode change mid-run). Never change the real display mode in a test.

**Accept when** a renderer recording shows frames shown and drawn, D13 fires in the uncapped run and not in the capped
one, a 117 FPS cap is found, and the display facts are stored.

### WP2. More from the outside without administrator rights
**Threads (Q2).** In the 1 Hz sampler (`sensor_sources.h` gets a `threads()` reading):
- List the game's threads with `CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD)`. This lists thread ids only; it reads
  nothing from the game.
- For each new thread: `OpenThread(THREAD_QUERY_LIMITED_INFORMATION)`, keep the handle, read `GetThreadDescription`
  once. Every tick: `GetThreadTimes` deltas → CPU share of one core per thread.
- Bounds: at most 512 tracked threads; store per tick the 32 busiest threads plus process totals; store every thread's
  name, first and last seen once (`session_facts`, kind `thread`).
- Names: drop control and text-direction characters, cut at 64 characters, plain text only.
- Denied handles are counted and reported as `denied`, never retried in a loop. If the inspection found anti-cheat
  evidence, skip thread handles and record "skipped: anti-cheat present".
- Preference `capture.sample_threads` (default on) to turn it off.

**More process and system counters (PDH, documented, no special rights):**
- `Process(<instance>)\Virtual Bytes`, `Thread Count`, `Handle Count`. Map the instance by `ID Process`, never by
  name, because two processes can share a name.
- `Processor Information(*)\% Processor Time` and `% Processor Performance` per logical processor.
- Measure cost with `tools/overhead.ps1` on the renderer with `--worker-threads 64`. The budget in
  `docs/validation/overhead.md` must still hold (median loss of 2 % average FPS, 5 % 1% low). If not, sample threads
  every 2 s and record why.

**Shader cache activity (Q3).** Directory metadata only (file count, total bytes, newest change time) at
start and end of a recording, for `%LOCALAPPDATA%\NVIDIA\DXCache`, `%LOCALAPPDATA%\NVIDIA\GLCache`,
`%LOCALAPPDATA%\D3DSCache`, and the Steam `shadercache\<appid>` folder when the game lives under `steamapps`. Bounded:
depth 2, 20,000 entries, 2 seconds. Store growth as a session fact. No file is opened.

**Rules.**
- D03 becomes evaluable from 1 Hz thread data: a thread above `hotThreadCoresD03` of one core in slow windows. At most
  "Likely" from 1 Hz data; a detailed run can confirm.
- D02 uses the same data as corroboration.
- New **D14 "Frame rate fell during the recording"**: split the recording into at least four phases; triggers when
  average frame time rises across phases by more than 15 % without recovering, with coverage met. Evidence: phase rates,
  and the busiest thread's CPU, private memory and GPU clocks in the same phases. Alternatives: more on screen as play
  goes on, memory growth, heat. Retest: repeat the same replay or route.

**Renderer.** `--thread-names` names the main thread and workers with `SetThreadDescription`.

**Tests.** Thread sampler with a scripted source (new, exited and reused thread ids, denied handles, 1,000 threads);
real: renderer with named workers, stored names match, `--cpu-work-ms 15` makes D03 trigger without elevation; PDH
instance mapping with two processes of one name; D14 fixtures (steady, falling, falling then recovering).

**Accept when** a non-elevated recording of the renderer shows its thread names and the busy main thread, overhead stays
within budget, and D03 reports a hot thread.

### WP3. More from the game's files, for every game (game closed)
**Signature scan** (`src/inspection/signatures/`, rules in `src/inspection/rules/signature_rules.json`, embedded and
versioned like `inspection_rules.json`):
- Reads the selected executable and the DLLs in its folder that the folder scan lists, non-executable sections first
  (`.rdata`, `.data`, resources), then executable sections that are not uniformly random. Streaming, 1 MiB chunks with
  overlap, cancelable, at most 512 MB and 60 s per inspection, below-normal priority.
- Each rule: id, area, label, a list of exact byte strings (ASCII and UTF-16), and the conclusion. Store rule id, module,
  section and match count. Never store surrounding text.
- Starting families: graphics APIs and device creation (D3D9/11/12, DXGI factory, Vulkan instance, OpenGL context);
  D3D12 features (root signature, pipeline state, mesh shaders, DirectX Raytracing); upscalers and latency (NGX, Streamline,
  FidelityFX, XeSS, Reflex); engines and versions (Unreal version banners, Unity, Godot, CryEngine, Source); middleware
  (FMOD, Wwise, Havok, PhysX, Bink, Oodle, PopcornFX, FaceFX, Lua, Mono, CEF, Scaleform); allocators (mimalloc, jemalloc,
  tcmalloc, rpmalloc, Unreal's binned allocator); job systems (oneTBB, Concurrency Runtime, task graph names); loading
  (DirectStorage, IoRing); video settings names (max FPS, VSync, refresh, window mode, render scale).
- Counts of compiler type names (MSVC `.?AV`/`.?AU`) are stored as a size measure only.
- Engine version from `UnityPlayer.dll`'s version resource where present.

**Encrypted or packed code.**
- Per section: entropy in 64 KiB chunks. An executable section with at least 95 % of chunks above 7.9 is "code stored
  encrypted or compressed". With an import table of one or two DLLs it is "code is unpacked when the game starts".
- New evidence area `protection` rows; the profile explains what it means for analysis.
- Deeper analysis refuses before starting Ghidra, with that reason (`InspectionService` refusal list), so the player does
  not wait minutes for an empty result.

**Function table.** Count `.pdata` entries as context ("about N functions"). `PeInfo` already parses `.pdata` for
the IL2CPP call scan; reuse it. Keep the ranges for WP5's CPU samples.

**Folder rules.** `inspection_rules.json` already covers most technology files. Add only what is missing: Unreal
pipeline caches (`*.upipelinecache`, `*.stablepc.csv`), the D3D12 Agility SDK (`D3D12\D3D12Core.dll`), Steam
`shadercache` presence.

**Tests.** Self-made PE fixtures (the existing `pe_fx_*` tooling) with known strings, UTF-16 strings, strings split
across chunk boundaries, a section of random bytes, a section of zeros, truncated files, a 600 MB sparse file for the time
limit, cancel. No real game file in any test.

**Accept when** the fixtures give the expected rule counts, the random-section fixture is reported as encrypted and
Deeper analysis refuses it with the reason, and a 600 MB file stops at the stated limit.

### WP4. Settings snapshots (Q1, Q4)
**Game settings readers** (`src/inspection/settings/`), read-only, at most 1 MiB per file:
- Unreal: `GameUserSettings.ini` under `%LOCALAPPDATA%\<Project>\Saved\Config\Windows` or `WindowsNoEditor`, where
  `<Project>` comes from the `<Project>\Binaries\Win64\<Project>-Win64-Shipping.exe` layout. Keys: `FrameRateLimit`,
  `bUseVSync`, `FullscreenMode`, `PreferredFullscreenMode`, `ResolutionSizeX/Y`, `sg.ResolutionQuality`, `sg.*`
  groups, `bUseDynamicResolution`.
- Unity: PlayerPrefs under `HKCU\Software\<company>\<product>`, with company and product from `<stem>_Data\app.info`.
  Keys `Screenmanager Resolution Width/Height`, `Screenmanager Fullscreen mode`, `UnityGraphicsQuality` (names carry a
  `_h<hash>` suffix; match the prefix).
- Other games: a small table `settings_locations.json` of known files (path pattern relative to Documents, Saved Games or
  `%LOCALAPPDATA%`, and format), plus "Choose settings file…" on the profile. Formats: INI, `key=value`, JSON, XML.
- A key dictionary maps names to meanings: frame cap (`maxfps`, `FrameRateLimit`, `fps_limit`…), background cap, VSync,
  refresh rate, window mode, resolution, render scale, upscaler, quality preset.
- Store per snapshot: file name (no folder), location category, change time, SHA-256, and recognized key/value pairs
  (value cut at 64 characters). Nothing else from the file.

**Windows settings that affect games** (read-only registry and APIs): hardware-accelerated GPU scheduling
(`HwSchMode`), Game Mode, the per-program GPU preference and "Optimizations for windowed games" for this executable
(`HKCU\Software\Microsoft\DirectX\UserGpuPreferences`), the active power plan (`PowerGetActiveScheme`, stored as
balanced, high performance, ultimate or other).

**NVIDIA profile (Q4).** First check the NVAPI licence (the SDK on GitHub) and record it in `THIRD_PARTY.md`; stop and
ask if it is not compatible. Then, behind an interface, a read-only DRS session: find the profile that applies to this
executable and read Max Frame Rate, Background Max Frame Rate, Vertical sync, Low Latency Mode, G-SYNC mode and Power
management mode. Never create, change or save a profile. NVAPI missing or refusing means `unsupported` with the reason.

**Use.**
- Snapshot when a recording starts and when the profile opens. Fill `TestConditions` fields still unknown, as `Detected`
  with provenance (new `detail` text on `Sourced<T>`: "game settings file", "Windows", "NVIDIA profile", "measured").
  Conditions schema becomes `ludoris.conditions/1.1`; 1.0 documents still load.
- Show conflicts plainly (the game file says one cap, the driver profile another).
- Comparisons list setting changes between two recordings automatically.

**Tests.** INI, key=value, JSON and XML fixtures (malformed, huge, hostile names and values, duplicate keys); Unity
registry reader against a test key `HKCU\Software\LudorisTest\…` created and removed by the test; Unreal location from a
fixture folder layout; NVAPI behind a scripted interface; a real read-only NVAPI test that reads the profile for the test
renderer's path and writes nothing (compare a DRS export before and after if the API allows it).

**Accept when** renderer recordings fill window mode, VSync and refresh as `Detected`, a fixture Unreal and Unity game
fill the cap and resolution from their settings, and nothing outside Ludoris's data folder is written.

### WP5. Detailed recordings, when Ludoris was started as administrator
**Probes first.** `tools/probe-trace-providers.ps1` (non-elevated part) and an elevated part the user runs once
(`tools/elevated-probes.ps1`, ask the user first; it only enables and stops Ludoris's own ETW sessions against the test
renderer). Record results in `docs/validation/insight-probes.md`:
- Tier U: `Microsoft-Windows-DxgKrnl` with its memory and residency keywords; `Microsoft-Windows-Kernel-Process` image
  keyword; `Microsoft-Windows-Direct3D11`, `Microsoft-Windows-D3D12` and `Microsoft-Windows-DXGI` for any pipeline or
  shader creation events.
- Tier K: `IMAGE_LOAD`, `VIRTUAL_ALLOC`, thread name events, file name events.
- For each: opens or not, event schema through TDH, events per second on the renderer.
WP5 builds every part against replay fixtures; each part is enabled for real only where its probe passed.

**Add to the detailed trace** (`detailed_trace_provider`, `etw_aggregator`), all filtered to the game's PID as now:
- **Libraries loaded.** Image load events → base name, image size, load time, in game folder or not, role from
  `module_roles.json` (graphics runtime, D3D12 Agility, NVIDIA user-mode driver, upscaler, audio, physics, overlay,
  capture tool, other). Store the base name and role, never the full path. The game's own image is identified by
  matching the selected executable's path and size.
- **Memory requests.** `VIRTUAL_ALLOC` events → per 10 ms bin: reserve, commit and release counts and bytes; a
  power-of-two size histogram; committed bytes seen through these events (with "the trace began after earlier
  allocations" stated).
- **Thread structure.** Thread start and end, names, the start address mapped to a library through image ranges;
  wake-ups from `ReadyThread` aggregated as waker→woken pairs of named threads (64 busiest pairs per bin); the core
  group (shared L3, from the inventory topology) each thread ran on, and moves between groups.
- **File reads by category.** Extension plus location category (game folder, user documents, driver shader cache, temp,
  system, other). Store no paths. Writes by the game's process to a driver shader cache count as shader-cache evidence
  (Q3).
- **CPU samples by library** (Tier P). Sample address → library through the same trace's image ranges (relative
  addresses, so ASLR does not matter). Inside the game's own image, map to `.pdata` function ranges: share of the busiest
  10 functions, as relative addresses, no names. For IL2CPP games inspected with the same build hash, map to REA's method
  addresses and show method names. For Ghidra results, map to its function entries.
- **GPU paging** (only if the DxgKrnl probe passed): per-process eviction and paging counts and bytes.

**Rules.** D05 uses paging evidence; D06 uses file categories; D07 uses wake-up pairs; D08 (Q3) uses shader-cache writes
near hitches; D09 uses memory request churn; new **D15 "Other programs' code runs inside the game"**: overlay or capture
libraries loaded into the game, with their CPU share when sampled.

**Renderer.** `--load-dll <t_s>` (loads a tiny self-built DLL at that time), `--alloc arena:<reserve_MB>:<commit_MB_per_s>`
(reserves up front, commits in steps), `--runtime-shaders <n>@<t_s>` (compiles n generated pixel shaders with
`D3DCompile` at that time and creates them, so the driver writes its cache), `--wake-chain` (the main thread wakes a
named worker every frame).

**Tests.** Replay fixtures for every new event type (truncated, lost events, thread id reuse, image unload and reload at
another base); aggregator bounds; label `detailed_real` for real runs, which need the user's elevated run.

**Accept when** an elevated renderer run lists the late-loaded DLL, the arena pattern, the named wake-up pair, the shader
compile burst with cache writes, and the CPU share of the renderer's own image and the driver.

### WP6. Estimates and the "How this game works" page
**Estimators** (`src/analysis/traits/`, version `traits/1.0.0`): pure functions from facts (all recordings of one build,
its inspection evidence, its settings snapshots) to `Trait { id, value, confidence, sources[], against[],
unknownBecause, findOut }`. The catalogue is Appendix A.

**Confidence.**
- **Observed**: a direct fact (a library was loaded, a setting has this value, frames shown were measured).
- **Likely**: two independent sources agree, or a guided experiment confirmed it.
- **Possible**: one indirect source.
- **Unknown**: with the reason (not recorded, needs administrator, no settings file found, encrypted code).
- Sources that disagree lower the item to Possible and show both.

**Explanations.** `src/application/traits_explain.{h,cpp}`, fixed text like `code_explain`: one or two plain sentences per
item, the technical name in brackets, "seems to" and "shows" for estimates, the same banned words ("causes", "slow",
"stutter"). Unknown items say what would answer them.

Example, memory:
> The game seems to reserve a large block of memory when it starts and use it gradually (4.1 GB reserved, 1.8 GB in use).
> Its memory stayed level when the same replay was played three times, so it seems to reuse memory rather than keep
> adding to it.

**Screens.**
- Game profile: a "How it works" section with six groups (graphics; processor and threads; memory; loading; frame pacing
  and display; libraries), and protection when present. Each item shows its confidence, its sources and "Why?", which
  lists the evidence and links to the recording timeline or inspection row. Unknown items have a "Find out" button.
- Session report: a short "What this recording showed about the game" block, with only items from that recording.
- Dev-harness screenshots for: a renderer profile with recordings, a protected-code fixture, a profile with no
  recordings. Check 100 % and 150 % scaling and keyboard use.

**CLI.** `games traits <game> [--build <id>]` and `sessions facts <session>`, JSON in the usual envelope. Report export
includes traits, redacted like the rest.

**Tests.** One fixture set per trait (positive, negative, contradiction, missing data); explanation text tests including
the banned-word check; old recordings without the new facts give "not recorded in this recording".

### WP7. Guided experiments ("Find out")
Turns `sessions retest-plan` into a flow in the app. Ludoris never changes a setting; it names the one change, then
checks afterwards that it happened.

| Question | One change | Keep the same |
|---|---|---|
| Is the graphics card the limit? | Lower render resolution or render scale | Everything else, same scene or replay |
| Is the processor side the limit? | A quieter scene, or a lower crowd or simulation setting if the game has one | Resolution and graphics settings |
| Is video memory tight? | Lower texture quality | Resolution, scene |
| Are hitches from loading? | Play the same route twice in a row (second run is warm) | Everything |
| Are hitches from shader compilation? | Compare the first run after a game or driver update with the second | Everything; Ludoris detects the update from the build hash and driver version |
| Does memory keep growing? | Play the same replay three times in one recording | Everything |
| Is the display or a cap the limit? | Change the refresh rate, VSync or frame cap | Everything else |
| Does another program interfere? | Close an overlay or capture program the player chooses | Everything |

- The player records run A, makes the change, records run B ("Watch for game launches" works for both).
- Ludoris checks comparability with WP4 snapshots and the existing comparison rules: same build, driver, display mode,
  and only the named setting changed. If not, it says what differs and does not draw a conclusion.
- Repeated identical runs give a noise floor; a difference inside it is "no clear change".
- A clear result raises the related trait and finding to "Likely", as DIAGNOSTICS.md "Controlled retest" describes.

**Tests.** Comparison fixtures for each template; a run pair with an extra changed setting is refused with the reason; a
pair inside the noise floor gives "no clear change".

### WP8. Documents, package, release check
- Update `user-guide.md` (How it works, Find out, what needs administrator and why, anti-cheat note), `LIMITATIONS.md`
  (what stays unknown, §8), `architecture.md`, `cli.md`, `THIRD_PARTY.md` (NVAPI if used), `live-game-testing.md`,
  `docs/package/README.txt`.
- `docs/validation/game-insight.md`: overheads, DB and spool sizes, probe results, what each trait was validated on.
- `package.ps1` and `smoke.ps1`; full suites in three presets; `e2e.ps1`; `ui-lifecycle.ps1`.

**Live test, by the user only:** one Unreal game, one Unity game, one game with protected code; each recorded normally
and, if the user chooses, once with Ludoris started as administrator. Record which items were right, wrong or unknown.
Results from real games are never committed.

---

## 6. Risks

| Risk | Handling |
|---|---|
| Thread sampling or extra counters cost frame rate | Measured against the existing budget; 2 s fallback; preference to turn off |
| Anti-cheat objects to thread handles | Lowest query right only; skipped when anti-cheat evidence exists; denied handled once; preference off |
| Estimates read as facts | Confidence on every item, "seems to" wording, "Why?" shows the evidence |
| A settings key is misread | Exact known keys only; "Why?" shows the key and value as read |
| Settings, module or thread names hold personal data | File and base names only, recognized keys only, values cut, redacted in exports |
| Extra frame columns grow the database and spool | Runs for modes; measured; spool default raised only with evidence |
| ETW volume from memory requests and wake-ups | Aggregated in bins with caps and drop counters, as the existing aggregator does |
| DxgKrnl or D3D providers do not open, or change between Windows builds | Probe-gated; schema checked through TDH; unavailable states |
| NVAPI licence or interface changes | Licence check first; behind an interface; unsupported state |
| Most players never start Ludoris as administrator | Every trait has a non-elevated route or says what more rights would add |
| Validation only on the self-made renderer | User live tests; traits stay "Possible" until real-game evidence supports a rule |

## 7. Order and size
WP1 and WP3 give the most for every game; start there. WP5's real validation waits for the user's elevated probe run; its
code does not. WP6 can start after WP1 and grows as the other WPs add facts. WP7 needs WP4. Expect WP1, WP5 and WP6 to
be the largest.

## 8. Left out, on purpose
- Reading the running game's memory in any form: module lists through `PROCESS_VM_READ`, Toolhelp module snapshots
  (which can start a thread in the target), `VirtualQueryEx` walks (need `PROCESS_QUERY_INFORMATION`), ETW stack walks
  (the kernel copies the game's stack). The user decided against this (2026-12-27).
- Heap tracing: Windows needs a per-game setting changed first, and Ludoris never changes OS settings.
- Input latency: input tracking stays off (spec).
- Network traffic of the game: possible through ETW, but a separate decision about privacy; not in this plan.
- Memory bandwidth and cache counters: need a driver.
- Changing priority, core affinity or any setting for an experiment: the player changes settings; Ludoris only checks.
- Any AI model: the user decided against it (2026-12-23).

## 9. Questions for the user
Q1 to Q4 were answered on 2026-12-28 (§2). Still to ask, when the time comes:
- Before WP5's elevated probe run, as for every elevated step.
- In WP4, if the NVAPI licence turns out not to allow shipping or calling it.

---

## Appendix A. Trait catalogue

Source letters: **P** PresentMon, **S** 1 Hz sensors, **T** thread sampler (Q2), **D** display sampler, **F** files
(inspection), **G** settings snapshots, **K** detailed trace (admin), **X** guided experiment.

| Group | Trait | Main sources | Best confidence without / with admin |
|---|---|---|---|
| Graphics | Graphics API family and version | F, P (`PresentRuntime`), K (libraries loaded) | Possible / Observed |
| Graphics | Window mode | P (`PresentMode`), G | Likely / Likely |
| Graphics | VSync | P (`SyncInterval`, shown cadence), G | Likely / Likely |
| Graphics | Variable refresh (G-SYNC) | P (shown intervals, tearing), G (Q4) | Possible / Likely |
| Graphics | Frame cap and where it is set | P (D11), G (game file, driver profile) | Likely / Likely |
| Graphics | Upscaler or frame generation available / loaded | F / K | Observed (available) / Observed (loaded) |
| Graphics | GPU work mix (3D, compute, copy) | S (per-process engines) | Observed / Observed |
| Processor | One thread near a full core | T, K | Likely / Observed |
| Processor | Number of worker threads and their load | T, K | Observed / Observed |
| Processor | Thread roles (main, render, audio, loading, workers) | T (names), K (start library), F | Possible / Likely |
| Processor | Which threads wake which | K | Unknown / Possible |
| Processor | Threads moving between core groups | K | Unknown / Observed |
| Processor | Where processor time goes (game, driver, libraries, Windows) | K (samples) | Unknown / Observed |
| Processor | Hot code areas in the game (named for IL2CPP) | K, F (`.pdata`, REA) | Unknown / Observed |
| Memory | Reserves address space up front | S (virtual vs private bytes), K | Possible / Likely |
| Memory | Grows in steps (loading) or steadily | S | Likely / Likely |
| Memory | Reuses memory or keeps adding | S across repeated runs, X | Possible / Likely (with X) |
| Memory | Allocation churn and block sizes | K | Unknown / Observed |
| Memory | Paging of system or GPU memory | K (hard faults, DxgKrnl) | Unknown / Observed |
| Memory | GPU memory use and headroom | S | Observed / Observed |
| Loading | Loads ahead or streams during play | S (I/O over time), K (file categories) | Possible / Likely |
| Loading | Loading technology (DirectStorage, IoStore, Oodle) | F, K | Possible / Observed |
| Loading | Shader compilation during play (Q3) | S (cache growth), K (cache writes) | Possible / Likely |
| Pacing | Frames shown vs drawn | P | Observed / Observed |
| Pacing | Frames queued ahead, time to screen | P | Observed / Observed |
| Pacing | Smoothness (animation error) | P | Observed when reported |
| Pacing | Display mode during play | D | Observed / Observed |
| Libraries | Middleware (audio, physics, particles, scripting, video) | F (files, signatures), K | Possible / Observed |
| Libraries | Other programs' code inside the game (overlays) | K | Unknown / Observed |
| Protection | Code encrypted in the file; anti-cheat present | F | Observed / Observed |

## Appendix B. PresentMon columns after WP1

| Column | Kept as | Used for |
|---|---|---|
| `MsBetweenAppStart`, `MsBetweenPresents`, `MsBetweenDisplayChange` | domains (as now) | frame rates, D13 |
| `MsCPUBusy`, `MsCPUWait`, `MsGPUBusy`, `MsGPUWait` | per frame (as now) | D01, D02 |
| `MsUntilDisplayed` | per frame (new column) | time to screen |
| `MsInPresentAPI` | per frame (new) | back-pressure |
| `MsGPULatency`, `MsGPUTime` | per frame (new) | frames queued, GPU gaps |
| `MsAnimationError` | per frame (new) | smoothness |
| `MsRenderPresentLatency` | per frame, only if measurement shows it differs from the others | time to screen |
| `PresentMode`, `SyncInterval`, `AllowsTearing`, `PresentFlags` | runs per stream (new table) | window mode, VSync, variable refresh |
| `PresentRuntime` | stream fact (new) | API family |
| `MsFlipDelay`, `AnimationTime`, `CPUStartQPC` | not kept | not needed |

## Appendix C. Test renderer additions
`--thread-names` (WP2); `--load-dll <t_s>`, `--alloc arena:<reserve_MB>:<commit_MB_per_s>`, `--runtime-shaders <n>@<t_s>`,
`--wake-chain` (WP5). Each writes a ground-truth marker so tests can line up the event with the recording. A D3D12 path
is not planned; API detection is tested with D3D11 and replay fixtures.
