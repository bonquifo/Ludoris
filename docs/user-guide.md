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
3. The game's **Files and code** tab shows what the files say (graphics API, engine, libraries) and what they cannot
   say.
4. **My hardware** takes a snapshot of this PC when you ask.

If a game is moved or reinstalled, open it in **My games** and choose **… → Locate program…**. Its reports stay with it.
Removing a game from the library never touches the game's files.

## Your games
Each card shows the game's official title with its launcher underneath. Ludoris reads the title and launcher from the
lists the launchers already keep on this PC (Steam, Epic Games, GOG, the Xbox app) and from Windows' list of installed
programs (Battle.net, EA app, Ubisoft Connect, Riot Client, Rockstar Games Launcher, Amazon Games, itch). Nothing is
sent anywhere, and only the title, the launcher and the store's number for the game are kept.

- A name you typed yourself is never replaced.
- A game none of the lists name shows **Launcher not identified**; set it under **… → Change launcher**.
- Without a picture of your own, a card uses the cover art the launcher keeps on this PC, where it keeps one (Steam,
  for now).

## The game page
Choose a game to open its page. **Record** and **Before you play** are at the top, with the launcher and the
anti-cheat state under the name. Escape or **My games** goes back to the same card.

| Tab | What it holds |
|---|---|
| **Overview** | The game's analysis from all of its recordings (below) and the system flow drawing |
| **Sessions** | The game's recordings; open one for its report, findings, timeline and retest |
| **Estimates** | Before you play |
| **How it works** | What the files, settings and recordings show about the game's insides |
| **Files and code** | What the program's files say, and Deeper analysis |
| **Settings** | Name, launcher, program, picture, anti-cheat, the readout and Settings now |

**Sessions** in the left bar lists recent recordings of every game, newest first. Filter by game or kind of recording,
or search by title. Opening one goes to that game's page at that recording.

## The game's analysis
**Overview** draws its summary and findings from **every** recording of the game, not only the last one. Each recording
still keeps its own report.

### The summary
At the top of **Overview**, the same sections for every game. A value that was not measured says so; it is never shown
as 0.

- **The headline** says what mostly limited the game (**Mostly GPU-bound**, **Mostly CPU-bound**, **Mixed**,
  **Frame-capped** or **No clear limit**) and whether it ran well.
- **The goal** is the frame cap in force (seen in the frames, or from the game's settings, the NVIDIA profile or VSync).
  The game meets it when at least 95 % of the cap is held for at least 90 % of play. Without a cap there is no number to
  hit, so the answer is how steady the frame rate is: **Smooth**, **Some hitches** or **Rough**. A cap the game reaches
  in less than 20 % of play is treated as no cap, and the summary says so.
- **What this PC can do** is worked out from the time the graphics card and the processor each spent on a frame in your
  recordings, never from their specifications.
- **Bottleneck** is said only when the goal is missed or the frame rate is uneven. A part that limits a game meeting its
  goal only **sets the pace**.
- **Your hardware** compares each part with what it can do: graphics card connection and power limit, Resizable BAR,
  memory speed and channels, processor boost, drive connections and screen refresh rate. **Below rating** is a fact about
  the PC, not a claim that it costs the game anything.

The same parts are marked on the drawing: **red** for a bottleneck or a weak link, **amber** for below rating or worth
watching, and no colour for a part that only sets the pace. Each mark is also written on the part and listed beside the
drawing.

The processor's rated figures (on **My hardware** and in these checks) come from a table shipped with Ludoris, built
from Intel's and AMD's specification pages, Wikipedia and BuildCores; My hardware names the source of your processor's
figures. It gives context only: no frame rate comes from it. A processor that is not in it has no rated figures, and a
figure its source does not state is left out.

- Recordings are combined only within one **setup**: the same game version, the same hardware and driver, the same
  stated or detected settings and the same kind of recording. Other setups are listed beside the current one, never
  averaged in. Choose another under **SETUP**.
- Combined frame rates are all frames divided by all time, and the 1% low comes from all recordings' frame times
  together, so a long recording counts for more than a short one.
- A finding says in how many recordings it happened: **Recurring** (at least two, and at least half), **Occasional**,
  **Seen once**, **Gone after a change**, **Not seen** or **Could not be checked**.
- A strength needs at least two recordings or 30 minutes in total.
- **Left out of the analysis** lists recordings under 2 minutes, and any you leave out yourself with **IN ANALYSIS** on
  the recording. Recordings imported from another PC are never mixed into this PC's numbers.

## Record a session
1. Choose **Record** on the game's page, or open **Capture**. Check the listed warnings.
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

## Anti-cheat and careful mode
Ludoris looks for anti-cheat software in three places, all read-only: the game's folder, the list of services and
drivers installed on this PC, and, as a game starts, which program started it and which anti-cheat programs are
running. It never opens, queries or waits on an anti-cheat process or driver. It knows Easy Anti-Cheat, BattlEye,
nProtect GameGuard, XIGNCODE3, Riot Vanguard, EA AntiCheat, Anti-Cheat Expert, the NetEase and HoYoverse game
protectors, PunkBuster, EQU8, Ricochet, FACEIT Anti-Cheat and the ESEA client; an anti-cheat it does not know is not
detected.

A game where one is found, or whose files have not been checked yet, is in **careful mode**:

| What Ludoris does | What it touches | In careful mode |
|---|---|---|
| Frame timing (PresentMon) | Windows' system event stream, not the game | On |
| Processor, memory, disk and graphics card readings | Windows counters and NVML; the game is opened only with "query limited information", as Task Manager does | On |
| Thread names and load | Opens each game thread with the lowest query right | **Off** |
| In-game readout | A see-through window over the game | **Off**, unless you turn it on for that game after a warning |
| Detailed recording (needs administrator) | Windows' kernel events | On, with a note |
| Game files, settings file, engine log after the game closes, shader cache, Deeper analysis | Files on disk | On |

The Capture page and the game page say when careful mode applies and why, and a report says what was off.

## Settings Ludoris reads
The game's **Settings** tab shows **Settings now**: the frame limit, VSync, window mode and similar keys from the game's own
settings file, a few Windows graphics settings, and the NVIDIA driver profile for the game. Ludoris only reads them; it
never writes a setting, and it keeps only the keys it recognizes, never the file.

- Unreal and Unity games are found in their usual places. Unity's saved settings in your user's registry
  (`HKCU\Software\<company>\<product>`) are read too, the same way. For other games, Ludoris looks the first time the game is
  launched (or its page is opened) in folders named after the game under Documents, Saved Games and AppData, takes the
  file with the most graphics settings it recognizes, and remembers it.
- If it picked the wrong file, use **Choose settings file…**. **Stop reading the found file** makes it leave that game's
  file alone. If nothing was found, it looks again at the next launch.
- Where two sources disagree (the game says one frame limit, the driver another), both are shown.
- Each recording stores what was read when it started, and **Retest comparison** lists what differs between the two.

## How this game works
The **How it works** tab puts what the files, the settings and your recordings show into one page:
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

## Unity and Unreal games
For games built with Unity or Unreal, Ludoris learns more from outside. From the files: the engine version and build
type, the render pipeline, packages and engine modules, and how the game's assets are packed. From a recording: which
threads are the main, render and worker threads and how busy they were (not in careful mode), and whether stutters line
up with memory clean-ups or shader warm-up. Games that report it also give PC Latency and per-frame timings. After the
game closes, the engine's own log is read once, and only recognized values are kept (graphics API, engine version, job
worker counts, memory set-up, shader problems), never its text. None of this reads the running game.

## Deeper analysis
**Deeper analysis…** on the **Files and code** tab reads the program's code, with the game closed and without ever starting it. It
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

## My hardware and the system flow
**My hardware** draws this PC: the board, processor, memory slots, graphics cards, drives, screens and the cables
between them, from what Windows and the graphics driver report. Drag to turn it, scroll to zoom, double-click to reset;
Tab steps through the parts and Enter shows one. **List** shows the same as cards, and is what you get if the PC cannot
start Direct3D 11. The power supply, case and cooling are not reported by Windows, so they are not drawn.

**System flow**, on the game's Overview and in every report, shows one recording, or all recordings of the setup, on
that drawing:
- pulses run along the links, faster and brighter where more moved; a dashed grey link was not measured;
- a bar under a part's name shows how busy it was, **Sets the pace** marks the part that limited the frame rate, and an
  amber mark is a finding (click it to open the findings); on the game's Overview the marks are the summary's instead
  (above);
- **Power** shows the graphics card's power against its limit, and the processor's where measured;
- for one recording, drag on the timeline to look at any stretch, choose the slowest moments or a finding's moments, or
  play it at four times speed.

The drawing shows stored measurements and findings only. It adds no conclusions of its own.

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
- **… → Export** on a recording writes a JSON, CSV or HTML report. File paths, computer and user names are removed unless you
  turn on "Include file paths in exports".
- **Preferences** shows how much is stored and can delete all recordings.
