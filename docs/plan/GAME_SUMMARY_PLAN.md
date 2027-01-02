# Game summary plan

A standard summary at the top of the game page. It has the same sections in the same order for every game, in plain
language, and is built from all recordings of the current setup. Where there is no data it says "not measured", never 0.

Status: **implemented 2026-12-31** ([what was checked and its limits](../validation/game-summary.md)). All numbers in
this document are made up.

User decisions (2026-12-31):
- Measured ceilings, never frame rates from spec sheets.
- The processor table ships with Ludoris and is updated with each release; **no network use at runtime**.
- The thresholds in §2.3 and §4 are accepted as starting values.
- The table covers all current x86-64 Intel and AMD desktop processors, with Xeon and Threadripper workstation parts.

## 1. The format

```
EXAMPLE GAME            3 recordings · 4 h 50 min · 3840 x 2160 · no frame cap

MOSTLY GPU-BOUND · SOME HITCHES
Graphics card 80 %  ·  Processor 2 %  ·  No clear limit 18 %
The graphics card sets the pace. It is not a bottleneck: the game runs at 97 % of what the
graphics card can draw at these settings. The hitches come from shaders being built.

HOW IT RUNS          Average 160 FPS · Slow moments (1% low) 105 FPS · About one hitch a minute
                     Steady at 120 FPS 95 % of the time
WHAT THIS PC CAN DO  Graphics card: about 165 FPS · Processor side: likely 180 to 260 FPS
WHAT IT USES         Video memory at most 40 % · Game memory 12 to 15 GB · Busiest thread 60 % of a core
TEMPERATURE, POWER   Graphics card 64 °C (68 °C highest), 450 W of 575 W, at the power limit 40 % of the time
                     Processor 90 W (150 W highest), boosts to 5.6 of 5.7 GHz · Temperature: not measured
YOUR HARDWARE        Graphics card link x8 of x16 · Memory at its rated 6000 MT/s · Screen at its highest 240 Hz
WHAT HOLDS IT BACK   Only things that cost performance
WHAT WORKS WELL      At most three
WORTH TRYING         At most two, tied to what was found
HOW SURE             What the answer rests on and what could not be checked
```

The summary replaces the Verdict, Strengths and Weaknesses panels. The trend chart, hardware diagram, findings list,
engine section and recent recordings stay below it. The CLI (`games analysis`) returns the same content as JSON.

**Stall rate** (added 2027-01-02 at the user's request): the share of recorded time spent in stalled frames, that
is, the frames the hitch detector marks, added up over their whole duration. Shown under HOW IT RUNS with seconds an
hour and the longest stalled frame, as a tile on the game page and on a recording's report. A long loading freeze or
a tab-out that holds a frame counts, because the recording cannot tell it from any other freeze.

## 2. The goal: what counts as good

### 2.1 Where the goal comes from (first that applies)
1. **A cap measured in the recording:** frame times cluster at a rate (rule D11). This catches caps set anywhere,
   including tools Ludoris cannot read.
2. **The game's own setting:** a frame cap read from its settings file (D-11, recognized keys only).
3. **The NVIDIA driver profile:** "Max Frame Rate", read-only (already read).
4. **VSync on:** the screen's refresh rate.
5. **None of these:** there is no goal, and good means **steady** (§2.3).

A cap the game reaches in less than 20 % of play is above what this PC can do. The summary says so ("The cap of 300 is
above what this PC reaches in this game") and treats the game as uncapped.

When frame generation is on, the cap is compared with whichever stream sits at it: shown frames if they cluster there,
otherwise rendered frames.

### 2.2 Holding the goal
A 5-second stretch **holds** the goal when its median rate is at least 95 % of the goal. The game **meets** its goal
when stretches that hold make up at least 90 % of play. Shown as "Holds 120 FPS 96 % of the time".

### 2.3 Steadiness (every game, and the test when there is no goal)
Good performance without a cap means a steady rate, not high highs and low lows. Three grades:

| Grade | When |
|---|---|
| Smooth | slowest 1 % of frames at most 4 ms longer than a typical frame, **or** 1% low at least 60 % of the median; **and** under 60 hitches an hour |
| Rough | slowest 1 % more than 12 ms longer **and** 1% low under 50 % of the median, **or** 300 hitches an hour or more |
| Some hitches | anything else |

"Typical frame" is the median rendered frame time. Hitches use the existing stutter count. The absolute test stops
high-rate games being graded down for variation nobody can see: at 300 FPS, a 1% low of 150 is 3.3 ms slower.

**Steady rate:** the rate the game holds 95 % of the time (1000 ÷ 95th percentile of the rendered frame time). The
summary can suggest it: "A cap at about 120 FPS would give steady frames 95 % of the time." Ludoris never sets it.

These thresholds are starting values in a versioned config (`summary_config/1.0`). They are tuned on synthetic
recordings, then on the user's recordings locally; real results are never committed.

## 3. What this PC can do: the formula

Based on **measured time per frame on each part, for this game at these settings**, as PREDICTION_ENGINE.md allows
("using independently measured CPU/GPU timing"). It never uses spec sheets or "bottleneck calculator" figures (§3.4).

Computed per 5-second stretch, over rendered frames only, then pooled over all recordings of the setup (weighted by
time):

| Figure | Formula | Confidence |
|---|---|---|
| Delivered rate **F** | 1000 ÷ median rendered frame time (ms) | observed |
| Graphics card ceiling **F_gpu** | 1000 ÷ median graphics-card busy time per frame | observed, "at least" when the card ran below its highest clock under load |
| Processor side, lower bound **F_cpu,lo** | 1000 ÷ median processor busy time per frame | observed |
| Processor side, upper bound **F_cpu,hi** | F ÷ busiest game thread's share of a core | likely; needs thread sampling |
| **PC ceiling** | min(F_gpu, F_cpu,hi) | as the weaker input |
| **Efficiency E** | F ÷ min(F_gpu, F_cpu,hi) | likely; needs thread sampling, otherwise "could not be checked" |

E uses the upper bound on purpose. Processor busy time includes in-frame waits, so F ÷ F_cpu,lo is close to 1 in
almost every recording and says nothing.

### 3.1 Why the processor side is a range
Processor busy time counts time from the start of a frame to when the game hands it over. Many games also wait for
the graphics card inside that time, so it can only be a **lower bound** on what the processor side could deliver.
The busiest thread gives an **upper bound**: if its work per frame stays the same, the rate cannot exceed the point
where that thread uses a whole core. The true value lies between the two, which is why it is shown as "likely 180 to
260 FPS". When the two bounds are within 5 % of each other, one figure is shown ("about 200 FPS"), and "How sure"
calls it approximate rather than a range.

For games with anti-cheat evidence, threads are not sampled (2026-12-28). The processor side is then "at least
F_cpu,lo" only.

### 3.2 What the formula says
- **Which part sets the pace, and by how much:** "The graphics card can draw about 165 FPS here; the processor side
  could likely keep up with 180 to 260."
- **Whether the game uses what the PC can do:** E of at least 0.9 means it runs at what this PC can do in this game at
  these settings. An E under 0.85 means neither the graphics card nor the busiest thread is full, so frames are lost
  to waits (synchronization between threads, storage, the driver). That is a real problem, shown as one.
- **Headroom, never a promised gain:** "A faster graphics card has room to help here; a faster processor does not."
  No percentages of gain, as the spec requires.

### 3.3 Graphics clock
When the card is not fully loaded it lowers its clock, so busy time grows and F_gpu understates what the card can do.
F_gpu is then labelled "at least". The ratio of the measured clock to the card's highest clock under load (NVML) is
shown, but the figure is not scaled by it.

### 3.4 Why not spec sheets
The spec forbids frame rates from specifications and generic GPU rankings. A fixed pair of parts gives very different
rates in different games: the same graphics card can have a ceiling several times higher in one game than another.
Measured ceilings give the real relationship between processor and graphics card for each game. Specifications are
used only for the rating checks (§6) and as qualitative context.

## 4. Pace, bottleneck and the diagram

### 4.1 Label
Each 5-second stretch is classed as graphics card, processor, frame cap or no clear limit, using the thresholds of
D01, D02 and D11, **over rendered frames**. Shares are over all stretches of the recordings shown.

| Label | When |
|---|---|
| Mostly GPU-bound | graphics card 60 % or more, processor under 20 % |
| Mostly CPU-bound | processor 60 % or more, graphics card under 20 % |
| Mixed | graphics card and processor each 20 % or more |
| Frame-capped | cap or VSync 60 % or more |
| No clear limit | anything else |

Stretches already count rendered frames only, with generated ones merged into the next rendered frame as D16 does
(rules/1.3.0). An earlier draft of this plan said otherwise; that was wrong.

### 4.2 Setting the pace is not a bottleneck
Something always sets the pace. It is a **bottleneck** only when it costs the player.

- **With a goal:**
  - Met: the cap sets the pace and no part is a bottleneck. The summary still shows the ceilings (§3).
  - Missed: in the stretches below the goal, the part that limits 20 % or more of them is a bottleneck.
- **Without a goal:**
  - The pace-setter is "the limit of this PC in this game", drawn as a plain outline.
  - If the grade is Some hitches or Rough, the slow frames are attributed. Findings come first: drive stalls, full
    video memory, low system memory, shaders being built, heat or background programs. Only otherwise is the split of
    busy time in the slowest 1 % of frames used, counting only those at least half as long again as the typical frame
    (in an even run the rest are ordinary frames). A part that causes them is a bottleneck.
  - Shader building is named as itself, never as "the processor is too slow".
  - If E is under 0.85, the cost is shown on the timeline ("something besides the processor and graphics card"),
    and no part is blamed.

### 4.3 Parts in the hardware diagram

| State | When | Shown as |
|---|---|---|
| Bottleneck | §4.2 | red: "Bottleneck" and why |
| Weak link | video memory 90 % full or more, system memory 10 % free or less, heat slowdown, or confirmed drive stalls, **and** the goal is missed or the grade is not Smooth | red: the reason |
| Below its rating | a check in §6 fails | amber: "x8 of x16" and the like |
| Worth watching | a weak-link condition while performance is good | amber: the reason |
| Sets the pace | sets the pace, not a bottleneck | plain outline: "Sets the pace, no problem" |

Every state is written on the part, so colour is never the only signal.

### 4.4 What is listed under "What holds it back"
- Never "GPU-bound" or "CPU-bound" as such.
- A finding is listed only if it was seen in at least 5 % of play, is not "inconclusive", and affects the rate, the
  steadiness or hitches.
- Each bottleneck, weak link and failed rating check is listed.
- With more than one recording, each finding says how many show it ("in 2 of 12 recordings"), counting only those
  that could check for it when some could not (2027-01-01).

## 5. Frame generation
- The label, ceilings, steadiness, hardware use, temperatures, power and diagram all use rendered frames.
- FPS figures show both: "220 shown, about 110 rendered".
- The goal is compared with the stream at the cap (§2.1).

## 6. Hardware below its rating
Every part is compared with what it can do. Each check ends as **at full rating**, **below (X of Y)** or **could not
be checked**. All are read without administrator rights; Ludoris never changes a setting.

| Check | Compared | Source |
|---|---|---|
| Graphics card link | lanes and PCIe generation against the maximum, **under load** (the link slows when idle to save power) | NVML, recorded each second during play |
| Memory speed | configured speed against the module's rated speed; the processor's official memory speed as context | SMBIOS and the processor table (§7) |
| Memory layout | one module, or modules sharing a channel | SMBIOS locators |
| Drive links | lanes and generation against the maximum, the game's drive first | Windows device properties |
| Screen | refresh rate against the highest the screen offers | already recorded |
| Graphics card power limit | set limit against the default | NVML |
| Resizable BAR | on or off | NVML (BAR1 size against video memory) |
| Processor boost | highest effective clock under load against the rated boost | "% Processor Performance" counter (already read) and the processor table (§7) |

- Below rating is **not** by itself a bottleneck: it is amber. Red follows §4.
- The effect is given only where it is known, otherwise "effect not measured".
- Advice says what to look at, not a diagnosis: "a drive in a slot that shares lanes with the graphics slot can halve
  them; see the motherboard manual". Or: "the memory profile (EXPO or XMP) may be off in the BIOS".
- Shown in the summary ("Your hardware"), on My hardware, and on the part in the diagram.

## 7. Processor table
Almost every rating comes from the parts themselves (SMBIOS, NVML, Windows). The processor table adds what they do
not report: rated boost clock, rated power, official memory speed, lanes and layout. It ships with Ludoris, is updated
with each release, and is never downloaded at runtime. This is not a spec deviation: PREDICTION_ENGINE.md allows
specifications as qualitative context with provenance, and the table never produces a frame rate.

### 7.1 What is in it
x86-64 processors from Intel and AMD:
- **Intel:**
  - Core desktop, 6th generation (2015) to 14th generation.
  - Core Ultra desktop (200S and later).
  - Xeon W workstation parts (Skylake-W and later) and Xeon E.
- **AMD:**
  - Ryzen desktop 1000 to 9000, including X3D and G parts.
  - Ryzen Threadripper and Threadripper PRO, every generation.

Left out: laptop processors, server parts (EPYC, Xeon Scalable) and other architectures. They can be added later the
same way. A processor not in the table shows "no rated figures"; nothing is guessed from a similar name.

**Size:** about 1,000 to 1,300 processors. That is roughly 200 to 300 KB as text, and under 100 KB compressed in the
ZIP (the ZIP is about 230 MB today).

### 7.2 Fields
Empty when the source does not state them, shown as "not known":
- **Identity:** vendor, model, family, code name, microarchitecture, launch quarter, socket.
- **Cores:** cores and threads; performance and efficiency cores on hybrid Intel parts; chiplets (CCDs) on AMD parts.
- **Clocks:** base clock and highest boost clock.
- **Cache:** L2 and L3, with 3D V-Cache marked.
- **Power:** rated power (AMD TDP; Intel base and maximum turbo power), and Intel's maximum temperature where stated.
- **Memory:** type, official speed and channels.
- **Connections:** processor PCIe version and lanes; integrated graphics.
- **Other:** unlocked (K, X) parts.
- **Provenance:** the source of the row.

### 7.3 Where it comes from
**Changed 2027-01-01 (user decision):** the table is built from a processor specification workbook the user supplies,
not from pages fetched from Wikipedia. Nothing is downloaded, by Ludoris or by the tool. The sources the workbook
compiles, and what is still unchecked about their terms, are in `docs/THIRD_PARTY.md`.
- Each row names its source. A value the workbook does not give stays empty; nothing is filled in from elsewhere.
- Only a junction limit is a maximum temperature; a case temperature is not.
- **Spot checks:** each release, a sample of rows is checked by hand against single manufacturer product pages.

### 7.4 Building and reading it
- **Regenerating:** `tools\hardware-table\update.ps1 -Workbook <file.xlsx>` reads the workbook, writes
  `data/processors.csv` and prints what changed. The developer reviews the changes before committing.
- **Validation:** a test checks every row: required fields, ranges (cores 1 to 512, clocks 0.1 to 7 GHz, power 1 to
  1000 W), units and unique model names.
- **Reading:** Ludoris reads the file at start. If it is missing or invalid, every processor shows "no rated figures"
  with the reason. It never crashes and never uses some rows of a bad file.
- **Matching:**
  - Uses the processor's brand string, read through CPUID as today, normalized: drop "(R)", "(TM)", "Processor",
    "16-Core", "13th Gen" and "CPU @ 3.60GHz"; ignore case and spacing.
  - Only an exact match on the model name counts. The CPUID family and model must also agree with the row's
    microarchitecture (`cpu_arch_table`), or the match is rejected.
- The table's date and row count are shown on My hardware.

### 7.5 What it is used for
Never to compute, rank or predict frame rates.
- **Boost check (§6):** the highest effective clock under load against the rated boost.
- **Power:** "122 W, rated 170 W". Processors may draw more than their rated power by design, and the summary says so.
- **Memory:** "6000 MT/s, above the processor's official 5600. That is normal with an EXPO or XMP profile."
- **Graphics link advice:** the processor's lanes, when explaining x8 of x16.
- **Thread figures:** the core layout behind "busiest thread 95 % of one of 16 cores".
- **My hardware:** the processor's rated figures, with the maximum temperature and the row's source.
- **Estimate page:** a qualitative comparison of a candidate processor, with provenance and no frame rate.

## 8. Work packages
1. **Limit of each stretch and the label:** one classification shared with the rules, and the shares (`src/analysis/`).
2. **Performance model:** per-stretch ceilings and efficiency, stored per recording so the page does not re-read
   millions of frames. This may need a migration. CLI `sessions model <id>`.
3. **Goal and steadiness:** goal sources in order, holding the goal, grades, steady rate, `summary_config/1.0`.
4. **Bottleneck and part states:** §4.2 and §4.3.
5. **Temperature and power:** pooled from the recorded channels. Processor effective clock as a channel, if it is not
   already kept.
6. **Rating checks:** new read-only probes for drive links, Resizable BAR, default power limit and memory rated speed.
   Graphics card link under load from the recorded channel.
7. **Processor table (§7):**
   - `tools\hardware-table\update.ps1`, `data/processors.csv`, the reader and the matching (`src/inventory/`).
   - The file in the package, `docs/THIRD_PARTY.md`, and a package check that the file is present and valid.
   - Uses on My hardware and the Estimate page.
8. **Summary on the game page:** the summary, diagram states, My hardware and CLI (`src/desktop/overview_page.cpp`,
   `src/desktop/flow_view.cpp`, `src/application/game_analysis.cpp`).
9. **Documents:** IMPLEMENTATION_STATUS, a validation note, and a pointer to this plan in the root `CLAUDE.md`.

Order: 1, 2 and 3 first (they change what is computed), then 6 and 7 (independent of each other), then 4, 5 and 8.

## 9. Testing
- **Synthetic recordings** for every label, goal source, grade, frame generation, unreachable cap and missing inputs.
  Missing inputs must show as "not measured", never as 0.
- **Real suite with the self-owned test renderer**, using its options:

  | Case | Renderer options | Expected |
  |---|---|---|
  | GPU-bound | `--gpu-load` | F_gpu within 10 % of the delivered rate |
  | CPU-bound | `--cpu-work-ms` | F_gpu well above the delivered rate; processor range contains it |
  | Capped | `--cap-fps` | holds its goal |
  | Hitches | `--hitch` | grade drops |

- **Processor table:** validation of every row; matching tests for brand strings of every vendor, family and naming
  style, including near misses that must not match; missing, empty and invalid files.
- The fast suite, `check-placeholders.ps1`, and screenshots from the `x64-desktop-dev` build on synthetic data.
- Real games are tested by the user.

## 10. Open
- The hand check of sample rows against manufacturers' pages (§7.3) before a release.
