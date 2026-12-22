# B3.5 / B3.6 validation: sensor sampler and adapter attribution

Status: implemented and validated on this host (RTX 5090 + AMD iGPU, Windows 11 build 26300, non-elevated administrator). Debug and Release both build clean (`/W4 /WX`) and pass.

## What was built (`src\capture\sensors\`)

| File | Role |
|---|---|
| `sensor_sampler.{h,cpp}` | `SensorSampler final : ICaptureProvider` (`name() == "sensors"`). One thread on a `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` timer, absolute QPC deadlines (no drift, no busy loop, stop wakes it immediately). `start()` fails only if the clock/sink are missing or the timer/thread cannot be created. `stop()` joins, runs the final attribution, closes sources and returns the statistics. |
| `sensor_engine.{h,cpp}` | `SensorTickEngine`: per-tick logic without threads (deltas, priming, wraparound, latching of denied sources, PDH aggregation, attribution feed). Driven with explicit timestamps in unit tests. |
| `sensor_sources.h` | `ISensorSources`: the injectable OS surface (all readings are `Measured<T>`). |
| `system_sensor_sources.cpp` | Real sources: `makeSystemSensorSources(HardwareService&)` and the overload taking `(shared_ptr<INvmlProvider>, listAdapters)`. |
| `adapter_attribution.{h,cpp}` | B3.6 state machine (`AdapterAttribution`), LUID and PDH instance-name parsers. |
| `sensor_metrics.h` | The metric ids, notes and the key sanitizer. |

Wiring: `providers.push_back(std::make_unique<SensorSampler>(makeSystemSensorSources(hardwareService)));` (the HardwareService must outlive the sampler). `ProviderContext::sampleIntervalMs` sets the interval (clamped 10 ms to 60 s); `SensorSamplerOptions` adds optional PCIe throughput (`pcieThroughputEveryS`, 0 = never, the default) and attribution parameters.

### Sources (all read-only, no elevation)
- Process CPU `GetProcessTimes`; memory `GetProcessMemoryInfo` (`PROCESS_MEMORY_COUNTERS_EX2`, `_EX` fallback); I/O `GetProcessIoCounters`; all with only the borrowed `PROCESS_QUERY_LIMITED_INFORMATION` handle (tested with a duplicated handle of exactly that right). Exit of the process is detected with `GetExitCodeProcess` and reported as `lost`.
- System CPU `GetSystemTimes`; memory `GlobalMemoryStatusEx` + `GetPerformanceInfo`.
- Storage: image path via `QueryFullProcessImageNameW`, volume to physical disk through the inventory's `StorageProbe::describePath` (`IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS`), then PDH `PhysicalDisk(<n> <letters>)` (read bytes/s, reads/s, avg sec/read, queue length). More than one extent or any failure gives `disk.mapping` = `ambiguous` with the reason, one sample per tick.
- GPU device: `INvmlProvider::sample(idx, {pcieThroughput=false})` on the adapter resolved from `ctx.adapterKey`.
- PDH `GPU Engine(pid_<pid>_*)\Utilization Percentage`, `GPU Process Memory(pid_<pid>_*)\Dedicated/Shared Usage`, `GPU Adapter Memory(luid_..._*)\Dedicated/Shared Usage` for the selected LUID (labelled "device aggregate"). Instances are expanded with `PdhExpandWildCardPathW`, tracked individually and reconciled (added/removed) on re-expansion so counters keep their history. Re-expansion: every tick while the process is not yet listed in the first 10 s, then every 10 s.
- PDH access: confirmed working as a non-elevated administrator (no rights needed for these counter sets). A denied counter would surface as `denied`, never retried in a loop. A localized-Windows path (PdhGetCounterInfo to find localized names) exists but was not exercised (English host).
- `QueryVideoMemoryInfo` is never called; nothing is labelled a game budget; per-process VRAM is labelled "OS-reported (WDDM)".

### Metric ids emitted
`cpu.process.cores`, `cpu.process.percent_of_system`, `cpu.system.percent`, `memory.process.{working_set_bytes,private_bytes,page_faults_per_s}`, `memory.system.{available_bytes,commit_bytes,commit_limit_bytes}`, `io.process.{read,write}_bytes_per_s` (reason carries "process I/O, not physical disk"), `disk.<n>.{read_bytes_per_s,avg_read_latency_ms,queue_length}`, `disk.mapping` (state when not one disk), `gpu.<key>.{utilization_percent,memory_used_bytes,temperature_c,clock_graphics_mhz,clock_memory_mhz,clock_sm_mhz,power_w,clock_event_reasons,pcie_gen,pcie_width}` (+ `pcie_tx_kb_per_s`/`pcie_rx_kb_per_s` only when enabled; `gpu.<key>.device` is the single state sample when NVML/adapter is unavailable), `gpu.process.engine.<luid>.<engineType>.percent` (summed over engine instances of the type), `gpu.process.engine` (state sample when no instance exists), `gpu.process.memory_{dedicated,shared}_bytes.<luid>`, `gpu.adapter.<luid>.memory_{dedicated,shared}_bytes`. `<key>` is the adapter key with non-alphanumerics replaced by `_` (`pci_0000_01_00_0`); the raw key is the `entityId`. `<luid>` is canonical `0x` + 16 lower hex digits. Engine types are lower-cased tokens (`3d`, `copy`, `compute_0`, `jpeg_decode_3`).

### Value rules (unit-tested)
A value exists exactly when status is `ok`; every non-ok sample carries a reason (a fallback reason is generated if a source gave none). First tick primes delta metrics (no sample); a counter that goes backwards gives `invalid` and re-primes; a denied/unsupported source is latched (queried once, then one non-ok sample per tick without calling it again); `Avg. Disk sec/Read` with zero reads is `not_collected`, not 0 ms; a PDH engine group with a still-priming instance is `not_collected` (no partial sums).

### Attribution (B3.6)
Per LUID a 3D or compute engine counts as active when its summed utilization is above a noise floor (default 0.5 %); a LUID is confirmed after 3 consecutive active ticks; first decision at that tick, then re-evaluated every 10 ticks and at stop. Order: selected active alone = `verified`; selected plus another = `ambiguous`; other NVIDIA without selected = `mismatch`; only non-NVIDIA = `not_nvidia`; unknown LUID = `ambiguous`; nothing at stop = `ambiguous`; before evidence = `pending`. `ctx.onAttribution(status, evidence)` is called from the sampler thread when the status changes, and once more from `stop()` with `"final": true` even if unchanged. Evidence per LUID: adapter key, vendor, name, selected flag, ticks active, longest streak, and per engine type peak/avg percent and ticks active.

## Commands run and results

```
cmake --preset x64-debug   -B out/build/sens-debug
cmake --preset x64-release -B out/build/sens-release
cmake --build out/build/sens-{debug,release} --target ludoris_capture_tests ludoris_capture_real_tests ludoris-test-renderer
ctest --test-dir out/build/sens-{debug,release} -L "^capture$" -R "(Sensor|AdapterAttribution|GpuInstance)"   -> 62/62 passed (both; 60 are the sensor tests below, 2 are lead-owned spool tests whose names contain "Sensor")
ctest --test-dir out/build/sens-{debug,release} -L capture_real -R SensorSamplerReal                         -> 6/6 passed (both)
powershell -File tools\check-placeholders.ps1                                                                -> OK
```
Unit tests: 8 parser, 16 attribution, 25 engine (scripted sources), 11 sampler thread tests (pacing within 25 ms of absolute deadlines over 2.3 s at 100 ms with no drift, stop joins in < 500 ms against a 30 s interval, idempotent stop/restart, no handle leak over 10 start/stop cycles via `GetProcessHandleCount`, overrun counts missed deadlines and re-anchors, attribution callback on change and at stop).

## Measurements (Release unless noted; this host)

- Per-tick cost on the sampler thread (own process, 1 Hz): median 1.2 ms, p95 4 to 7 ms (the expansion ticks), max 5 to 7 ms. Debug: median 2.3 ms, max 10 ms. PDH collect+read alone: median 0.6 ms, max 4 to 6 ms (expansion).
- `open()` (adapter lookup, volume-to-disk mapping, PDH setup) runs once on the sampler thread, so `start()` returns immediately: 230 to 345 ms the first time in a process, 3 to 6 ms afterwards (cached DXGI). Reported as `open_ms`.
- Sampler thread CPU after open(), 26 s at 1 Hz: 0.15 to 0.18 % of one core (cycle counter, Release and Debug); `GetThreadTimes` is quantized to 15.6 ms and read 0 to 0.18 %. Target < 0.5 %: met. `missed_ticks` = 0 in every real run.
- Process CPU of a thread burning one core: median 1.000 cores (Release), 1.015 (Debug).
- Own-process PDH GPU Engine instances already exist at the first expansion (the test process is listed with 3D/copy/etc. engines at about 0 %).
- Fresh renderer process: engine instances were visible 0.2 to 0.5 s after launch; the first valid utilization value 1.2 to 1.5 s after launch (two PDH collections are needed for a rate). No multi-second delay observed, so the 10 s fast re-expansion window is generous.
- Renderer on the RTX 5090 (`--gpu-load 40000 --cap-fps 60`): 3D engine on the 5090 LUID median 60.1 %, max 60.5 %; NVML utilization median 64 to 67 %; power max 279 W; graphics clock max 2910 MHz; process dedicated GPU memory 56.5 MB; attribution `verified` at tick 4 and at stop. The renderer's startup LUID equals the inventory LUID of the 5090.
- Renderer on the AMD iGPU with the 5090 selected: attribution `not_nvidia`; 3D on the iGPU LUID up to 125 % (the AMD driver reports above 100 % per engine); the 5090 LUID showed 0.02 to 0.05 % of 3D time for that pid (device enumeration), which is below the 0.5 % floor. Without the floor ("any nonzero") this run would have been `ambiguous`; that is why the floor exists.
- NVML on the RTX 5090: every channel was `ok` (utilization, memory used, temperature, graphics/memory/SM clocks, power, clock-event reasons, PCIe gen 5 and width x8 at idle). Nothing was unsupported on this host. PCIe throughput (opt-in) was `ok` (tx 2.7 to 3.9 MB/s, rx 8.9 to 10.7 MB/s at idle) and made that tick take about 62 ms, as documented for the inventory.
- Storage: the volume of the test exe (`C:`) mapped to `disk.1`; read bytes/s, queue length and latency were ok (latency `not_collected` on ticks with no reads).
- A process that exits mid-run (self-owned helper): process-level samples turn `lost` ("the process has exited") while system-level samples continue.

## Deviations from the brief
1. The "active" test is above a 0.5 % noise floor instead of strictly nonzero (measured noise on a non-rendering adapter, see above). Configurable through `AttributionOptions::activeThresholdPercent`.
2. The final attribution callback is always delivered at stop (with `"final": true`), not only on change, so the stored evidence covers the run.
3. Per-LUID process GPU memory ids carry a LUID suffix (`gpu.process.memory_dedicated_bytes.<luid>`); the plain id is used only for the explanatory not-collected sample.
4. Metric ids follow the brief; they differ from `src\domain\metric_registry.cpp` (`process.cpu.core_equivalents`, `gpu.util_percent`, ...). The id strings live in one header (`sensor_metrics.h`) so a mapping to the registry names is a local change if the analysis layer needs it.
5. `ISensorSources::open()` runs on the sampler thread (not in `start()`), so `start()` never blocks on DXGI/volume/PDH setup; a failure there is reported as non-ok samples, not as a start error.

## Not validated
- A protected / anti-cheat process: the `denied` path for `GetProcessIoCounters` (and a failing `OpenProcess`) is covered only by scripted sources; no such process was touched.
- Localized Windows (PDH counter-name fallback) and non-English instance names.
- Multiple identical NVIDIA cards, hybrid laptops, adapter mapping ambiguity beyond the scripted cases; a spanned/RAID volume (scripted only).
- Long runs (30 minute sessions), system suspend/resume and QPC regressions inside the sampler.
- Real games (never launched by design); ASan configuration.
