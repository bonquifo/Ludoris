# Game page plan: what was checked

Checks for [GAME_PAGE_PLAN.md](../plan/GAME_PAGE_PLAN.md). Development PC: AMD Ryzen 9 9950X, RTX 5090 and AMD
integrated graphics, three NVMe drives, Windows 11 build 26300, a non-elevated account. No real game was inspected or
recorded.

## Processor power without admin (WP3, 2026-12-30)
`Get-Counter` from a non-elevated PowerShell:

- **Energy Meter** is present: `\Energy Meter(RAPL_Package0_PKG)\Power` read 101,361, in milliwatts, about 101 W at
  the time, with one instance per core besides the package.
- **Power Meter** is present but has no instances (`The specified instance is not present`).

So the sensor sampler records `cpu.package_power_w` from the Energy Meter package instance where it exists, and records
nothing on a PC without it.

## This PC's drawing facts (`hardware diagram`, 2026-12-30)
Mainboard maker and product; four memory slots, two used; RTX 5090 with power limit 600 W, two fans, current link
PCIe x8 (lower generation while idle); AMD graphics marked as built into the processor; three NVMe drives with their
negotiated links; one monitor on HDMI. The power supply is listed as not reported by Windows.

## The drawing and the flow view (WP8, WP9, 2026-12-30)
Screenshot harness (`ludoris.exe --data-dir <copy of an e2e data folder> --dev-screenshots <out>`, `x64-desktop-dev`) at
150 % and at 100 % (`QT_ENABLE_HIGHDPI_SCALING=0`), reviewed by eye:

- this PC, and four example machines: two graphics cards, a laptop, many drives and screens, missing data;
- the list view, and the screen shown when Direct3D 11 cannot start;
- one recording, all recordings, the power view, the drawing with animations off (arrows);
- CPU-bound, storage-stall and no-NVML cases, made by changing one real recording's figures in the harness.

No accessibility finding. The drawing gives a screen reader its parts as a list in Tab order.

What the review found and what was changed: drives hidden behind the graphics card (card moved down, M.2 sticks moved
up), labels over the processor, a blank drawing after the harness's forced failure, a clipped stretch list, a clipped
tab title at 100 %.

| Measure | Result |
|---|---|
| Frame on the AMD integrated GPU (`QT_D3D_ADAPTER_INDEX=1`), 758 × 440, read-back included, mean of 100 | 1.50 ms (target 4 ms) |
| `ui-lifecycle.ps1`: report open, window in front, four 10 s windows with pulses moving | 1.37, 1.41, 1.09, 2.90 % of one core |
| The same, four windows with the pulses still, taken in turn with them | 0.61, 0.15, 0.16, 0.00 % of one core |

**The plan's limit of 1 % of one core is not met.** Moving pulses cost about 1 to 1.5 % of one core (under 0.1 % of
this processor). How it went:

- At 30 frames a second with the labels repainted on every frame: 5.66 %.
- Labels no longer repainted, unchanged shapes' settings no longer rewritten, neighbouring shapes drawn in one call:
  Ludoris's own frame code takes 0.04 ms.
- What remains is Qt and the graphics driver presenting the whole window, about 1 ms of processor time a frame, most
  of it in the driver's own threads. It grows with the frame rate (at 5 frames a second it was near the still figure),
  so the rate is now 15.
- The animation also stops while the drawing is scrolled out of view, and, as before, whenever Ludoris's window is not
  in front, so a game being played pays nothing.

Earlier single 8 s windows gave 0.6 % and 2.4 % for the same build; the alternating measurement replaced them.

Not checked: a laptop, a second dedicated graphics card, a PC without Direct3D 11, the arrows with Windows' own
animation setting off (the harness switches them on for one view; the setting itself was not changed), and a screen
reader by ear.

## Final checks (WP10, 2026-12-30)
| Command | Result |
|---|---|
| `test.ps1 -Preset x64-release -Suite all` | 1135 tests, 0 failures, 6 skipped (need an elevated account, or one without capture rights) |
| `test.ps1 -Preset x64-asan -Suite all` | 1134 tests, 0 failures, 7 skipped (the same, and the sampler overhead test) |
| `e2e.ps1 -Preset x64-release -Seconds 130` | passed: 8 recordings, measured and scaled estimates, export and import |
| `ui-lifecycle.ps1`, plain, `-CloseWhileRecording`, `-Watch` | passed |
| `overhead.ps1` | see [overhead.md](overhead.md) |
| `package.ps1`, `smoke.ps1` | 229.7 MB, 2769 files; passed. The Qt DLLs are the same four as before (Core, Gui, Svg, Widgets); shaders are inside the program |
| `check-placeholders.ps1`, `check-publish.ps1` | passed |

The release and AddressSanitizer test runs were made before the last change to the drawing's frame code (draw merging
and frame rate), which no automated test covers; the screenshot harness, the lifecycle modes, `package.ps1` and
`smoke.ps1` ran after it.

The installed copy was replaced but not started. The database upgrade to schema 6 was tried on a copy of the user's data
with the new `ludoris-cli maintenance check` (no database or file issues), and the copy was deleted.

## For the user to check
No real game was inspected or recorded. See "The game page, the drawing and the game analysis" in
[live-game-testing.md](../live-game-testing.md).

