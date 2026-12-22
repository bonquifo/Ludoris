# Work package B1 / requirement H1 validation: hardware inventory

Date: 2026-12-21. Library `ludoris_inventory` (`src/inventory`), CLI `hardware snapshot|adapters|capabilities|explain`, tests in `tests/inventory`.
Everything below ran non-elevated. No game, PresentMon or ETW session was started, nothing was installed, there was no network access.

## Commands and results
| Command | Result |
|---|---|
| `cmake --build out/build/inv-debug --target ludoris_inventory_tests ludoris_inventory_real_tests ludoris-cli` | OK, `/W4 /WX` clean |
| `ctest --test-dir out/build/inv-debug -L inventory` | 123/123 passed (103 `inventory` + 20 `inventory_real`) |
| `cmake --build out/build/inv-release ...` (same targets) | OK, `/W4 /WX` clean |
| `ctest --test-dir out/build/inv-release -L inventory` | 123/123 passed (103 + 20) |
| `ludoris_unit_tests` (label `unit`, Debug, after the additive DTO changes) | 50/50 passed |
| `powershell -File tools\check-placeholders.ps1` | OK (no placeholder markers in `src\`) |
| Search of all new files for user names and user-profile paths | none found |

Note: `-L inventory` is a regex and also matches `inventory_real`. Use `-L "^inventory$"` for the host-independent unit label only.

## Host facts reported (this machine)
- CPU: AMD Ryzen 9 9950X, family 26 model 68, reported as "Zen 5 (Granite Ridge)" by `cpu_arch_table v1`; 16 cores, 32 logical processors, 1 processor group. Caches are per instance: L1d 48 KiB x16, L2 1 MiB x16, L3 32 MiB x2.
- Memory: 134,813,700,096 bytes usable, 137,438,953,472 bytes installed; 2 x 64 GiB DDR5 at 5600 MT/s (SMBIOS 3.7, 2 of 4 slots populated). Channel mode is `not_collected` ("not verifiable") and is never inferred from module count.
- OS: Windows 10.0.26300.10251 (DisplayVersion 26H2).
- GPUs: RTX 5090 (driver 621.47, NVML 13.621.47, `pci:0000:01:00.0`, mapping `exact_pci`, NVML index 0, link Gen2 x8 at idle and max Gen5 x16) and an AMD Radeon iGPU (`pci:0000:79:00.0`, mapping `not_nvidia`). The Basic Render Driver software adapter is excluded and listed under `excludedSoftwareAdapters`.
- HAGS: the registry value `HwSchMode` is unset (state `unknown`); D3DKMT WDDM 2.7 caps report enabled for the RTX 5090 and not supported for the iGPU. The snapshot records both so the confounder is visible.
- Storage (3 NVMe drives mapped from volume to physical drive): CT4000T710SSD8 (PCIe 5.0 x4, F:), Samsung 990 PRO 4TB (PCIe 4.0 x4, C:), WD_BLACK SN7100 2TB (PCIe 4.0 x4, E:). `hardware snapshot --game-path` on a repository path mapped to C: / Samsung 990 PRO / PCIe 4.0 x4.
- Display: 3840x2160, 240.016 Hz (rational refresh), HDR on.
- Rights: non-elevated, not in Performance Log Users.

## Capability statuses on this host
- ok: `adapter.nvidia_present`, `nvml.loaded` (NVML 13.621.47, `nvml.dll` embedded signature verified as NVIDIA Corporation before loading), `nvml.utilization`, `nvml.memory`, `nvml.clocks`, `nvml.temperature`, `nvml.power`, `nvml.clock_event_reasons`, `nvml.pcie_link`, `nvml.pcie_throughput`, `pdh.gpu_engine` (1004 instances), `pdh.gpu_process_memory` (67), `pdh.physical_disk` (4), `smbios.memory_devices`, `storage.link_info`.
- denied: `etw.realtime_rights`, `frames.presentmon` (binary verified: SHA-256 matches `presentmon.lock.json`, Intel signature valid; rights are missing), `etw.detailed_kernel`, `etw.cpu_sampling`. Each carries remediation text that points to the single consolidated elevated setup and never to bypassing a protection.
- unsupported: `nvml.process_memory` (NVML lists processes but reports per-process memory as N/A under WDDM), `deep.ghidra` (not configured).
- `hardware explain etw.realtime_rights` returns status `denied` with meaning and remediation; `hardware explain nope` returns an error envelope with exit code 2.

## What the tests prove
- `inventory` (103, no hardware): SMBIOS type 16/17 parsing with bounds checks, extended size/speed, empty slots, truncated and malformed tables, serial and asset tag never read; adapter mapping qualities (exact_pci, vendor_device_unique, ambiguous, nvml_unavailable, not_nvidia); NVML status mapping, init/shutdown pairing, preference for new symbols with deprecated fallbacks, per-channel statuses, skipped PCIe throughput option; capability registry and probes with injected fakes (all-ok, denied, unsupported, missing NVML); snapshot assembly (a missing value is null with a status, never 0); storage logic (`classifyDiskExtents`, PCIe link text, bus-type names, long-path prefix); signature-verification helpers.
- `inventory_real` (20, this host): NVIDIA `exact_pci`; AMD `not_nvidia`; logical processors equal `GetActiveProcessorCount`; RAM equals `GlobalMemoryStatusEx`; SMBIOS serial and asset strings never appear in the snapshot; NVML sample status Ok on all expected channels; cross-check against `nvidia-smi` (name, driver, total memory within tolerance, max link, bus id; DXGI dedicated VRAM within 5% of NVML); repository-drive NVMe mapping with link info; Unicode and long paths; capability registry; denied rights; PresentMon verification; a JSON walk asserting no unreported zeros; HAGS confounder; `nvml.dll` signature.
- Measured NVML sample cost: about 61 ms per full sample (Debug and Release), dominated by two blocking `nvmlDeviceGetPcieThroughput` calls (about 20 ms each). With `NvmlSampleOptions{pcieThroughput=false}` a sample takes about 0.02 ms and the two throughput channels are reported `not_collected` ("not requested"). A 1 Hz sampler should choose the option deliberately.

## Not validated or limited (honest list)
- Ambiguous, spanned, RAID and Storage Spaces volume mapping is validated only through the pure `classifyDiskExtents` unit test; this host has only single-disk NVMe volumes. A volume with several extents on one disk is treated as one device, with a `mappingNote`; only several distinct disks yield `ambiguous` (a deliberate refinement of the brief).
- No non-NVIDIA PCIe link information (the iGPU reports link as unsupported/not collected); PCIe link speed encoding 1..6 = Gen1..Gen6 was confirmed empirically on this host's three NVMe devices and GPU only.
- PCI domain is assumed to be 0 because D3DKMT gives only bus/device/function.
- Memory channel mode cannot be verified without privileged tools; it is always `not_collected`.
- `nvml.process_memory` is unsupported under WDDM on this host.
- `deep.ghidra` is not configured here; discovery only checks that `support\analyzeHeadless.bat` exists and never runs it.
- ETW and PresentMon rights are denied here; nothing was executed to prove otherwise. PresentMon is checked by file hash and signature only.
- Intel hybrid cache sizes that differ between core types are reported `ambiguous`; this is covered by unit tests only, not on hardware. The microarchitecture table is deliberately small (Intel family 6 models 0x8E and 0x9E are omitted because they are ambiguous without stepping); unknown models return null with a status.
- Only one NVIDIA GPU is present, so multi-NVIDIA mapping (`vendor_device_unique` / `ambiguous`) is tested with fakes only.
- DXGI dedicated VRAM and NVML total memory differ by about 1.3% on this host; both are reported with their own source.
