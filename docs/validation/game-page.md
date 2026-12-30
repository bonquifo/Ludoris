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
