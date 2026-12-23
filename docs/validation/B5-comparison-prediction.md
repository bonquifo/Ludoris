# B5.1-B5.7 comparison, prediction, export and end-to-end

Status: implemented; fixture tests and one end-to-end run with real captures of the self-owned test renderer pass.
Nothing here has been tried on a real game. Overhead (B5.8) is recorded separately.

## What was built
| Part | Files | Notes |
|---|---|---|
| Comparison key and mismatch matrix | `src\analysis\compare\` | Each field is `match`, `differs`, `unknown` or `confounder` (GPU driver, OS build). `compare/1.0.0` |
| Estimates | `src\analysis\predict\` | Exact runs, matched range, paired scaling with held-out pairs, or `insufficient_evidence`. `predict/1.0.0` |
| Reference records and reports | `src\analysis\report\` | `ludoris.reference/1.0` import and export; JSON, CSV and HTML export, redacted by default |
| Desktop or laptop | `src\inventory\form_factor.*` | SMBIOS chassis type 3, then battery presence |
| Schema | `src\storage\migration_0002.cpp` | `estimate_sources` roles |
| CLI | `src\cli\commands\compare.cpp` | See `docs\cli.md` |
| End-to-end | `tools\e2e.ps1`, CTest label `cli_e2e` (Release only) | Launches only `ludoris-cli` and the test renderer |

Choices worth knowing:
- Negotiated storage link and form factor are compared and shown, but an unknown value does not block an exact match.
  GPU, VRAM, CPU, RAM capacity, RAM speed, storage class and every test condition must be known.
- Imported records hold summaries only. They cannot be analysed again and never appear as local results in the game list.

## Tests
`powershell -File tools\test.ps1 -Preset x64-debug -Suite fast`: 763 tests, 0 failures, 0 skipped. All prediction and
comparison inputs are synthetic, including the specification fixture (baseline 50/52/54, ratios 1.20/1.25/1.30, median
65, range 60 to 70.2 before widening).

## End-to-end run
`powershell -File tools\e2e.ps1 -Preset x64-release` on the reference host, non-elevated: **passed**. Eight 18-second
captures, 3 s warmup, 1280x720, fixed seed.

| Item | Result |
|---|---|
| Render scale 1.0, 4 runs | 97.7 to 98.9 average FPS |
| Render scale 0.5, 4 runs | 335.2 to 352.4 average FPS, median 346.9 |
| First estimate, one run per setting | `insufficient_evidence` |
| Measured estimate | `measured_reference`, matched range, 4 runs |
| Paired-scaling estimate | 349.4 FPS (330.3 to 353.5); 3 training pairs, 1 held-out pair, held-out error 0.2 % |
| One-pair comparison | only `render_scale` differs; D01 retest reading `supports`, `likely` |
| Export, import into a second folder, integrity check | passed; no user name or repository path in the exports |

The scaling figure shows that the calculation and its held-out check work on a very repeatable synthetic load. It says
nothing about accuracy on a real game.

In the first capture only 577 of 1,729 presents were reported as displayed, nearly all of the loss after the fifth second.
The cause was not observed; a covered renderer window would explain it. Ludoris recorded the others as not displayed, and
the application frame rate agrees with the other three runs.

## Found and fixed: analysis of a session with a warmup never finished
The first end-to-end run hung in `sessions analyze` and reached about 65 GiB of memory before it was stopped.

- **Cause:** a warmup without a selected segment became a selection window ending at the largest 64-bit value. The window
  builder stepped from the start to that end in 1 s steps. Coverage for such sessions would also have been near zero.
- **Scope:** the code was in B4 (commit `21f4c81`). B4 tests and captures used no warmup.
- **Fix:** an open end now resolves to the last recorded frame; windows never extend past the recording, also for a
  selected segment with a large end; segment ends above 1,000,000 s are rejected.
- **Regression tests:** `FrameMetricsTest.OpenEndedWindowEndsAtTheLastRecordedFrame`,
  `DiagnosticServiceTest.WarmupAndOverlongSegmentsStopAtTheEndOfTheRecording`.
- `tools\e2e.ps1` now gives every CLI call a time limit.

## Not validated
- Any real game, and any estimate across real hardware or settings changes.
- Import of a record produced on a different machine.
- Laptop detection on a laptop (chassis parsing and the decision table are fixture-tested; this host is a desktop).
