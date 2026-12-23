# Ludoris user guide

## What you need
- Windows 11 x64.
- An NVIDIA graphics card with a current driver (sensor readings come from the driver's NVML library).
- Your Windows account in the **Performance Log Users** group. Add it once from an administrator terminal with
  `net localgroup "Performance Log Users" <your account> /add`, then sign out and in. Ludoris never does this for you and
  never asks for elevation. Without it the capture screen shows **limited mode**.

## First run
1. Unzip anywhere and start `ludoris.exe`.
2. **Add game**: choose the game's program file (or its folder). Ludoris reads the files; it never starts the game.
3. The **game profile** shows what the files say (graphics API, engine, libraries) and what they cannot say.
4. **My hardware** takes a snapshot of this PC when you ask.

If a game is moved or reinstalled, open it in **My games** and choose **Locate the program…**. Its reports stay with it.
Removing a game from the library never touches the game's files.

## Record a session
1. Open **Capture**. Check the listed warnings.
2. State the settings the game is running with (**Change test conditions**): resolution, preset, render scale,
   upscaling, frame generation, ray tracing, frame limit, VSync, and a name for the route you will play. Ludoris cannot
   read a game's settings; anything you leave as "Not stated" stays unknown.
3. Choose **Arm capture**. Ludoris moves to the tray.
4. Start the game the way you normally do and play.
5. Quit the game, or click the tray icon and choose **Stop & review**. A recording also stops at its time limit
   (30 minutes).

"Detailed CPU and I/O tracing" adds per-process file and disk evidence and has its own overhead; use it for short
follow-up runs. Per-thread CPU evidence additionally needs Ludoris itself to be started elevated.

## Read the results
- **Session report**: average frame rate, **1% low**, 99th percentile frame time, the frame-time chart and the main
  finding.
- **1% low** here is the frame rate that corresponds to the 99th percentile frame time (1000 / P99 ms). Other tools
  define it differently, so compare numbers only between runs measured the same way.
- **Trace inspector**: frame time, GPU busy time, CPU cores in use and file reads around a chosen moment. It shows what
  happened at the same time, not what caused it.
- **Findings**: each rule is either found, not found, or could not be checked (with the reason). A finding is evidence,
  not proof.

## Test a change
1. From **Findings**, choose **Plan a retest**. Change **one** setting in the game yourself.
2. Play the same route for about the same time.
3. **Retest comparison** shows the change in average and 1% low. One pair of runs is weak evidence: repeat it.

## Estimates
**Before you play** shows a number only when there are measurements to support it:
- **Measured**: comparable recordings of this game on this hardware and settings exist.
- **Estimated**: a range scaled from your own comparable runs, shown only if it predicted held-out runs well.
- **Not enough evidence**: no number, with a list of what is missing.

To get an estimate, record the same route several times at each setting you care about. There is no estimate for hardware
nobody has measured: import a reference someone exported from Ludoris (**Compare → Import a reference**).

## Sharing and deleting
- **Sessions → ⋯ → Export** writes a JSON, CSV or HTML report. File paths, computer and user names are removed unless you
  turn on "Include file paths in exports".
- **Preferences** shows how much is stored and can delete all recordings.
