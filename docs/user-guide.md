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
   You can also give Ludoris the path when you start it, `ludoris.exe "<path to the program or folder>"`, or drag the
   program onto `ludoris.exe` in File Explorer. It opens **Add game** with that path chosen; nothing is read until you
   choose **Inspect game files**. A desktop shortcut to a game will not work, only the program itself or its folder.
   If the game is already running, choose **Running programs…** and pick it from the list of programs with a window.
3. The **game profile** shows what the files say (graphics API, engine, libraries) and what they cannot say.
4. **My hardware** takes a snapshot of this PC when you ask.

If a game is moved or reinstalled, open it in **My games** and choose **Locate the program…**. Its reports stay with it.
Removing a game from the library never touches the game's files.

## Record a session
1. Open **Capture**. Check the listed warnings.
2. State the settings the game is running with (**Change test conditions**): resolution, preset, render scale,
   upscaling, frame generation, ray tracing, frame limit, VSync, and a name for the route you will play. Ludoris fills
   in what it can read from the game's, Windows' and the driver's settings when the recording starts, marked as
   detected; what you state yourself is never replaced. Anything neither stated nor read stays unknown.
3. Choose **Arm capture**. Ludoris moves to the tray.
4. Start the game the way you normally do and play.
5. Quit the game, or click the tray icon and choose **Stop & review**. A recording runs from launch until the game
   closes. If you want a limit, set **Preferences → Longest recording** (1 to 120 minutes; "No limit" by default). A long
   recording also ends if its temporary space reaches 2 GB (many hours), or if the PC sleeps. A detailed recording keeps
   its own short limit. Long recordings make the database large:
   hundreds of megabytes an hour at high frame rates.

### Record automatically
Turn on **Preferences → Watch for game launches** (off by default) and games in your library are recorded as they start,
with nothing to arm. Turn on **Start with Windows** too if it should work from sign-in.

- Ludoris stays in the system tray, also after you close its window. **Quit** from the tray icon ends it.
- It checks the running programs every 2 seconds. Recording begins a few seconds after the game, so the very start of a
  launch is missed. It records each launch once, ends when the game exits (or at your time limit, if you set one), and
  does not restart if you stop it.
- No window appears, and nothing is drawn over the game unless you turn on the in-game readout.
- Only games whose program path was saved are watched. Choose the game's own program, not its launcher.
- A game that was updated is inspected again as it starts, which reads its files once.
- Automatic recordings have no test conditions, so the settings are unknown. For comparisons and estimates, arm the
  capture yourself and state them.
- Recordings add up: roughly 160 MiB per hour of play at 190 frames per second, more at higher frame rates.

### New games
While watching, Ludoris also asks about a program that fills the screen and is not in your library. Turn that off under
**Preferences → Offer to add new games**.

- It shows a Windows notification, a bar in the Ludoris window and two buttons in the tray panel. **Add and record**, or
  a click on the notification, adds the program with its path, inspects it, and records it (now if it is still running,
  otherwise when it next starts). **Not a game** means it is never asked about again.
- Windows often holds notifications back while something is full screen. Ludoris repeats it once after you leave the
  program.
- It asks once each time Ludoris runs, and only about the program in front of you. A game in a window is not noticed:
  add it with **Running programs…**. Common browsers, video players and office programs are never asked about.

### In-game readout
Turn on **Preferences → In-game readout** (off by default) to see the frame rate, frame time and recording time in a
corner of the game while a recording runs. Choose the corner under **Readout corner**. Everything else is in the report
afterwards.

- It takes no clicks or keys and never takes focus. It is Ludoris's own window; nothing is added to the game.
- It shows while the game's window is in view and disappears when you minimize the game or switch to something that
  covers it.
- It does not appear over exclusive fullscreen. Use the game's borderless or windowed mode.
- The setting applies from the next recording, whether you arm it or it starts by itself.
- A window over a game can change how Windows displays it. For comparisons, record both runs with the readout on, or
  both with it off.

"Detailed CPU and I/O tracing" adds per-process file and disk evidence and has its own overhead; use it for short
follow-up runs. Per-thread scheduling, loaded libraries and processor samples additionally need Ludoris itself to be
started elevated.

## Settings Ludoris reads
The game profile shows **Settings now**: the frame limit, VSync, window mode and similar keys from the game's own
settings file, a few Windows graphics settings, and the NVIDIA driver profile for the game. Ludoris only reads them; it
never writes a setting, and it keeps only the keys it recognizes, never the file.

- Unreal and Unity games are found in their usual places. For other games, Ludoris looks the first time the game is
  launched (or its profile is opened) in folders named after the game under Documents, Saved Games and AppData, takes the
  file with the most graphics settings it recognizes, and remembers it.
- If it picked the wrong file, use **Choose settings file…**. **Stop reading the found file** makes it leave that game's
  file alone. If nothing was found, it looks again at the next launch.
- Where two sources disagree (the game says one frame limit, the driver another), both are shown.
- Each recording stores what was read when it started, and **Retest comparison** lists what differs between the two.

## How this game works
**How this game works** on a game's profile puts what the files, the settings and your recordings show into one page:
graphics, processor and threads, memory, loading, frame pacing and display, libraries, and protection.

- Every item says how sure it is. **Observed** is a direct fact. **Likely** means two independent sources agree, or a
  guided experiment confirmed it. **Possible** means one indirect source. **Unknown** says why, and what would answer it.
- **Why?** lists what the item rests on. These are estimates from the outside: Ludoris never reads the running game's
  memory, and it says "seems to" where it is estimating.
- Some items need a **detailed recording**, which needs Ludoris started as administrator: which libraries the game
  loaded (including overlays), where processor time goes, its busiest functions, and how threads hand work to each
  other. Ludoris never asks for administrator rights itself.
- For a Unity IL2CPP game, run **Deeper analysis** as well: the busiest functions then have their names instead of
  addresses. The names are kept in Ludoris's own data folder.
- Thread names and loads are read from outside with the least access Windows offers. Games with anti-cheat software are
  skipped, and you can turn it off under **Preferences → Record thread names and load**. A thread the game starts while
  you play can take up to 30 seconds to appear.
- A session report has a link to what that one recording showed.

### Find out
The right side of the page runs a guided experiment: pick a question, pick the recording you made before, change the one
thing named, record again and choose **Compare**. Ludoris checks from the settings that only that thing changed (if
something else did, it says what and draws no conclusion), and treats a difference no bigger than your own runs vary by
as no clear change. Ludoris never changes a setting itself.

## Deeper analysis
**Deeper analysis…** on a game's profile reads the program's code, with the game closed and without ever starting it. It
asks first whether you are authorized to analyze that software. Some games' licence terms forbid this kind of analysis;
whether to run it is your choice. Protected programs are refused.

### Unity and .NET games
Nothing to set up. Ludoris reads the game's own code files, which usually takes seconds, and looks for code that can:

- ask for a memory cleanup, create game objects or reuse them from a pool;
- load files while the game waits, or in the background;
- start threads, hand work to background threads or Unity jobs, take locks or wait;
- change the frame rate limit, screen sync or render resolution, or search the scene for objects.

It also says whether such a call can be reached from code that runs every frame.

The files are read by [REA](https://github.com/morluto/rea), which ships inside Ludoris. REA is made to be used by AI
agents; Ludoris uses only its two file readers, with no agent, no AI model and no network.

- With a Unity **IL2CPP** game, calls the compiler merged into their caller, or made through pointers, are not visible.
- When a game's names are scrambled, only counts are shown.
- A protected game, or an engine version Ludoris does not know, is reported as unreadable.
- It needs about 4 GB of free memory.

### Other games
Programs written in C++ and the like are read with Ghidra, on Java. Both come with Ludoris, so there is nothing to
install or set up. This shows which Windows functions the code calls. It does not name the game's own functions. A small
program takes under a minute; a large game can take many minutes, and Ludoris gives up after 15. **Cancel** stops it.

To use your own copies instead, open **Preferences → Program analysis tools** and choose a **Ghidra** folder (12.x) or a
**Java Development Kit** folder (Ghidra 12.2 needs JDK 25, 12.1 needs JDK 21). **Clear** goes back to the ones that come
with Ludoris. If you pick the folder a ZIP unpacked into, Ludoris uses the installation inside it.

The included Ghidra is the official release with the parts Ludoris does not use left out, such as its window program's
documentation, extensions, debugger and processors other than x86 and ARM64.

### Reading the results
Open **Inspect structure**. Each area begins with a few plain sentences, then lists what they rest on; a line under the
title says how much code was read. A program whose code is stored encrypted or compressed is refused, because nothing in
the file is the code that runs. These results show what code *can* do, not how often, or whether it runs while you
play. They never change a finding, a comparison or an estimate.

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
