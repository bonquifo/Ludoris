# Game summary plan: what was checked

Checks for [GAME_SUMMARY_PLAN.md](../plan/GAME_SUMMARY_PLAN.md), 2026-12-31. Development PC: AMD Ryzen 9 9950X,
RTX 5090 and AMD integrated graphics, three NVMe drives, Windows 11 build 26300, a non-elevated account. No real game
was inspected or recorded. Every figure comes from synthetic inputs or the self-owned test renderer.

## Automated
| Check | Result |
|---|---|
| `test.ps1 -Preset x64-release -Suite all` | 1189 tests, 0 failures, 6 skipped (they need ETW admin rights) |
| `test.ps1 -Preset x64-asan -Suite fast` | 1101 tests, 0 failures |
| `summary-real.ps1 -Preset x64-release` | all four cases below passed |
| `package.ps1`, `smoke.ps1` | passed; the ZIP holds `data\processors.csv` |
| `check-placeholders.ps1`, `check-publish.ps1` | passed |

New tests cover every label, goal source, grade, frame generation, a cap out of reach, missing inputs, every rating
check, and the processor table (every shipped row, brand strings of each naming style, near misses, bad files).

## The test renderer (`tools\summary-real.ps1`)
One recording of 140 s per case, 720p.

| Case | Renderer options | Summary |
|---|---|---|
| Graphics-bound | `--gpu-load 40000` | Mostly GPU-bound, Smooth; graphics ceiling 100 FPS against 100 delivered |
| Processor-bound | `--gpu-load 1000 --cpu-work-ms 11.3` | Mostly CPU-bound, Smooth; processor range 88 to 89 FPS against 88 delivered |
| Capped | `--gpu-load 4000 --cap-fps 60` | Frame-capped, goal 60 from the cap seen in the frames, held all the time |
| Hitches | `--gpu-load 20000`, an 80 ms stall every 2 s | Mostly GPU-bound, Rough (1,711 hitches an hour); the processor marked as behind the slowest frames |

## Looked at
Screenshot harness (`x64-desktop-dev`) on the hitch recording: the summary panel, the diagram with the processor red
and the graphics card amber (its link runs at x8 of x16 on this PC), and the processor's rated figures on My hardware.

## Faults found by these checks, and fixed
- A part that went from "sets the pace" to "bottleneck" kept both texts.
- The slowest 1 % of frames of an even run are ordinary frames, so a few stalls were blamed on the wrong part. Only
  frames at least half as long again as the typical one are counted now (`model/1.1.0`).
- A part with next to nothing to do gave ceilings such as "at least 70922 FPS"; above 1000 the summary says "over 1000".
- Long statements were cut off on the drawing; each now has a short form there.
- `e2e.ps1` still expected 15 findings; there have been 16 since the frame generation rule.

## Limits
- **A cap just out of reach is not a goal.** As the plan says, a cap held in less than 20 % of play is set aside. A game
  at 100 FPS under a 120 cap, which never reaches 114, is therefore graded on steadiness, not reported as missing 120.
- **A perfectly even workload can look like a cap.** With no cap stated, work that takes the same time every frame at
  a common rate (100 FPS, say) is classed as capped. The first processor-bound case showed this at 10 ms a frame.
- **Older recordings** lack the card's default power limit, its BAR1 size and the memory modules' bank names, so those
  checks are missing or say "not checked" for them.
- **My hardware** judges only what needs no recording: memory speed and layout, power limit, Resizable BAR and drives.
- **Estimates** has no choice of a candidate processor, so the processor comparison the plan lists is not there.
- **Processor table:** 3,244 rows, built on 2027-01-01 from a specification workbook the user supplied (no network).
  Every model of the earlier Wikipedia table is in it, and every row's name survives the brand normaliser. It gives no
  memory speed for 111 of 275 AM4 and AM5 chips (the 9950X among them), so the note on the processor's official speed
  is left out for them. Checked for form and ranges and against the workbook for a sample, **not** against
  manufacturers' pages; the plan asks for that by hand at each release. The terms of the workbook's sources have not
  been checked.
- Not tried: a laptop, an AMD or Intel graphics card as the recording card, and any real game.
