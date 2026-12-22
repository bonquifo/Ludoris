# Ludoris implementation status

Living record. Updated after every work package with commands run and actual results.

## Decisions (2026-12-21)
- Max 2 concurrent subagents.
- Installing dev tools, JDKs and SDKs that add value is pre-authorized.
- One elevated run allowed; all admin-only steps are consolidated in `tools/elevated-setup.ps1` (end of B3).
- Repo is public on GitHub. Commit and push per work package.
- Installer deferred until the user reviews the finished product. R1 ships a portable ZIP.
- The user tests live games personally. Claude never launches or captures a real game.
- Spec deviations D-1 to D-6 (MASTER_PLAN §3.3) presented; no objection raised.

## Phases
| Phase | Status |
|---|---|
| B0 environment and domain | **complete** 2026-12-21 (see docs/validation/B0.md) |
| B1 local state and inventory | not started |
| B2 static inspection | not started |
| B3 collection | not started |
| B4 analysis | not started |
| B5 comparison, prediction, export | not started |
| G1 backend gate | not started |
| U1 desktop UI | blocked until G1 |
| U2 gameplay lifecycle | blocked until G1 |
| R1 release | not started |

## Requirement matrix
| Req | Status | Evidence |
|---|---|---|
| T1 (build/test harness part) | partial | B0: Debug/Release/ASan x 50 unit tests green; scripts in tools/ |
| S1, H1, C1, C2, A1, A2, P1, DB1 | not started | |

## Known limitations
See MASTER_PLAN §11.

## Commands
```
powershell -File tools\bootstrap.ps1
powershell -File tools\build.ps1 -Preset x64-release
powershell -File tools\test.ps1 -Preset x64-release -Suite fast
out\build\x64-release\bin\ludoris-cli.exe doctor
```

## Host capability state (from `ludoris-cli doctor`, 2026-12-21)
- Not elevated; not in Performance Log Users -> real PresentMon/ETW capture is **blocked** until the user runs `tools/elevated-setup.ps1` (written at the end of B3).
- RTX 5090 (driver 621.47) plus AMD iGPU present.
