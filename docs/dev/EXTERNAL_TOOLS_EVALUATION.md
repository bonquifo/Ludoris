# External performance-tool evaluation (2026-12-22)

Question: can any NVIDIA or Intel tool replace or improve Ludoris's own frame and sensor collection? Each candidate was
judged against the project rules in `CLAUDE.md`: no injection or hooks, no services or drivers, no elevation, no overlays,
data stays local, and the repo is public (no third-party binaries or proprietary headers committed).

Nothing in this document was installed. The FrameView installer was downloaded, its archive payload was unpacked into a
scratch directory outside the repository, and the files were read. No installer, service or driver was run.

## Verdicts

| Resource | Verdict | Reason |
|---|---|---|
| NVIDIA FrameView app | **Not a dependency; cross-check source** | Built on PresentMon, so it measures the same Present/Display events we already capture. A FrameView CSV is a useful independent comparison (see "Cross-check" below). |
| PresentMon (GitHub, MIT) | **Core frame source (already used)** | Pinned 2.6.1 console app, hash-verified by `tools\bootstrap.ps1`. |
| PresentMon SDK / service | **Not used** | As far as the plan's source reading shows, the service is needed for the GUI, the SDK and hardware telemetry; installing it means a privileged service. The console app needs no service. Not examined further. |
| NVIDIA NVML | **Already used** | GPU clocks, power, temperature, utilization, VRAM, clock-event reasons. Board power is included. |
| NVIDIA NVAPI | **Not needed now** | Not evaluated in depth. FrameView uses it for board power, which NVML already provides. Revisit only for a specific missing signal. |
| NVIDIA Streamline / Reflex | **Game-developer SDK, not for outside monitors** | Integrated by a game's developer. Its output (latency markers) is the useful part; see "App-emitted markers". |
| **NVIDIA FrameView SDK** | **Rejected** | See below. |

## FrameView SDK findings

Package contents (FrameView 2.0 installer, a self-extracting 7z archive wrapping NVIDIA's installer):

- `SDK\{Public,Private}_{Debug,Release}\FvSDK.h` and import libraries (`FvSDK_x64.lib`, `FvSDK_x86.lib`, UWP) with PDBs.
- A licence agreement for NVIDIA SDKs plus a FrameView supplement, the app licence, a README documenting the CSV columns,
  a third-party licence file, `Settings.ini`, a driver/service cleanup script and an ETW manifest.

API surface (about 15 functions, session based): `FvSDK_Initialize`, `CreateSession`, `StartSession`, `EnableMetrics[2]`,
`SampleData`, `ResetSampling`, `ReadData`, `StartBenchmark`, `StopBenchmark`, `ReadBenchmarkData`,
`ReadBenchmarkPerFrameData`, `StopSession`, `DestroySession`, `Shutdown`.

Metrics exposed: average FPS, 1% low, 99th percentile FPS, render latency, render-present latency, average software PC
latency, per-GPU clock, memory clock, temperature, utilization, fan speed, voltage and board power, CPU utilization,
frequency, package power and temperatures, process name. Per-frame records contain only `MsBetweenPresents`,
`MsBetweenDisplayChange`, `MsPCLatency`, process id, swap chain and frame id. Everything except the PC-latency value and
some NVIDIA power figures is a subset of what Ludoris already collects.

Why it is rejected:

1. **It is a client for FrameView's own background components.** The status codes include `FV_SERVICE_ERROR` and
   `FV_LIBRARY_NOT_FOUND`, and the bundled cleanup script refers to a service (`FvKMDSvc`) and a kernel-mode driver
   (`FrameViewKM_x64.sys`) installed under System32. Installing those needs administrator rights and adds a kernel driver
   and a service, both forbidden by the project rules. (The installer's executables and the driver itself could not be
   unpacked with the extractor available, so the service and driver are inferred from the cleanup script and error codes,
   not inspected.)
2. **Legal.** The licence forbids reverse engineering and copying outside the permitted distribution, and requires that the
   SDK never become subject to an open-source licence. Distribution is only allowed inside an application with material
   additional functionality. A public repository must not contain the header or libraries.
3. **No gain.** The data is derived from the same PresentMon pipeline.
4. FrameView also bundles MinHook and a legacy injection-based overlay; the product does hooking in some modes, which
   Ludoris must not.

Documentation, not behaviour: all statements above come from the SDK's own files and NVIDIA's public pages. Nothing was
executed.

## App-emitted markers (the useful finding)

Games that support NVIDIA Reflex or PC Latency Stats emit latency markers (simulation start, render submit, present
start and end, with a frame id) as ETW events. FrameView's `MsPCLatency` column is built from those events, and NVIDIA's
public developer documentation describes them as an ETW source, not a hook. PresentMon 2.6.1 ingests app-provided markers
too: the pinned header already contains `MsBetweenSimulationStart`, `CPUStartQPC`, `MsBetweenAppStart`, `MsCPUBusy` and
`MsGPULatency`.

Consequences for Ludoris:

- `app_frame` (`MsBetweenAppStart`) is the app-start domain; where a game does not provide markers PresentMon derives it
  differently. This has not been verified against a real log from either case (needs the elevated capture and the user's
  live-game tests). The finding is therefore recorded as a capture fact per stream, not assumed (see B3 normalizer
  `app_markers` statistic and the B4 metrics notes).
- Values absent from a log are `null` with a status, never 0.
- Reflex/PCL-only features such as end-to-end PC latency are reported only when the game supplies the markers.

## Cross-check with an external log

Plan: `sessions crosscheck <session> --external <csv>` (B5). It reads a PresentMon or FrameView CSV that the user produced
themselves, read-only and offline, and compares frame-time statistics against the stored Ludoris session. The result is
labelled "agreement between two measurements", never "truth". The reader lives in `src\analysis\external`. Nothing from
the external file is stored unless the user asks, and paths and user names are never echoed.

## Sources

- NVIDIA FrameView page and 2.0 user guide: https://www.nvidia.com/en-us/geforce/technologies/frameview/
- NVIDIA FrameView 2.0 release notes: https://www.nvidia.com/en-eu/geforce/technologies/frameview/release-notes/
- NVIDIA Streamline getting started (Reflex verification step names the "FrameView SDK" installer): https://developer.nvidia.com/rtx/streamline/get-started
- NVIDIA PC latency overview: https://developer.nvidia.com/blog/understanding-and-measuring-pc-latency
- PresentMon: https://github.com/GameTechDev/PresentMon
