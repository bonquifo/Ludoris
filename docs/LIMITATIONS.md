# Limitations

What this version cannot do, or has not been shown to do.

## Not yet validated
- **The game page, the game analysis across recordings, careful mode, the Unity and Unreal facts, the 3D drawing and
  the system flow have only been tried with Ludoris's own test programs and made-up test data.** No real game or
  anti-cheat software, and no laptop, second graphics card or PC without Direct3D 11. See
  `docs/validation/game-page.md`.
- **Frames shown, threads, settings, estimates and guided experiments have only been tried with Ludoris's own test
  programs and made-up test data.** No real game, and none of the detailed recordings that need administrator rights.
  See `docs/validation/game-insight.md`.
- A thread the game starts while being recorded can take up to 30 seconds to appear (about 10 when it is busy), so
  short-lived threads can be missed. Looking at the thread list more often would cost noticeable processor time.
- **No real game has been recorded.** All capture validation used Ludoris's own test renderer (Direct3D 11, windowed).
  Vulkan, Direct3D 12, exclusive fullscreen, launchers, anti-cheat protected games and very long sessions in real games
  are untested.
- Tested on one PC: Ryzen 9 9950X, RTX 5090 (driver 621.47) with an AMD integrated GPU, Windows 11 Home build 26300.
  There was no clean-machine or second-GPU test.
- Capture overhead measured with the command-line tool was within the goals at the median, but the exact cost could not
  be separated from run-to-run noise on this PC. The same measurement with the window-based app open has not been run.
- The real taskbar tray interaction, a screen reader pass, window snapping and moving between monitors of different
  scaling were not checked by hand.

- **Deeper analysis has not been run on a real game.** It was checked on a small Unity 6 project built for the test (Mono
  and IL2CPP), on Unity's own 10 MB editor library, and on Ludoris's test renderer (Ghidra).

## Deeper analysis
- It reads files only, so it shows what code can do, never what runs, how often, or what it costs.
- Only Unity and .NET games have their own functions named. Other programs need Ghidra and show Windows functions only.
- "Every frame" means reachable within 4 calls from `Update`, `LateUpdate`, `FixedUpdate`, `OnGUI` or `OnRenderImage`
  (XNA: `Update` and `Draw`). Deeper chains, coroutines and calls through events or delegates are listed without that
  mark, a lambda counts as part of the function that defines it, and an override reached only through its base method may
  be missed.
- At most 12 places are listed for each kind of call, and at most 12 of a game's assemblies (64 MB each) are read.
- Unity IL2CPP: calls the compiler merged into their caller, and calls through pointers, interfaces or generic code, are
  not seen. Only metadata version 31 has been tried. When the report about a very large game exceeds the reader's limit,
  only the number of classes and functions is shown.
- The reader needs about 4 GB of free memory and used 1.6 GB for a 10 MB assembly. Reading game code stops after 5
  minutes.
- The reader is REA on Node.js. It is started with file-access limits, but Node.js cannot limit network access; Ludoris
  runs only REA's two local file commands.
- The included Ghidra is stopped after 15 minutes, which a large game can exceed. Its databases that name Microsoft
  runtime functions built into a program are left out: the counts are the same, those functions are just unnamed.
- Java cannot run from a folder whose name has characters outside the Windows code page (for example Chinese characters on
  an English Windows). Ludoris kept in such a folder says so instead of analyzing native games; move it. Games in such
  folders are analyzed from a temporary copy.
- `ludoris-cli doctor` reports Ghidra from the `GHIDRA_INSTALL_DIR` variable or the included copy, not from a folder chosen in
  Preferences.

## By design or by platform
- Frame timing needs membership of **Performance Log Users** (or running elevated). Ludoris never elevates itself.
- Per-thread CPU scheduling, hard page faults and CPU sampling need Ludoris to be started elevated. Without that, "one
  thread near a full core" rests on one-second samples of the threads, and parts of storage-stall detection report that
  they could not be checked.
- Shader compilation is only estimated, from the graphics driver's shader caches growing: there is no supported source
  for pipeline-creation events, and a game can compile without the cache growing.
- Video memory pressure is never asserted: eviction and residency data are not available.
- Frame-generation frames cannot be classified with PresentMon 2.6.1.
- Board-level GPU sensors (power, temperature, clocks) describe the whole card, not only the game.
- The memory channel mode cannot be verified, so it is shown as unknown.
- Launchers are not followed: choose the game's own program, not the launcher.
- Noticing new games relies on the program filling the screen: windowed games are not noticed, and a full-screen
  program that is not a game may be asked about. Windows may hold the notification back while the screen is full. A
  program Ludoris may not look at (some protected games) is neither noticed nor listed under **Running programs**.
  Neither has been tried with a real game, and clicking the notification itself has not been tested.
- Titles and launchers come from the launchers' own lists. A game none of them names shows "Launcher not identified",
  and launchers change their formats. Cover art is shown only where a launcher keeps a plain picture file (Steam).
- Anti-cheat software is recognized only from a list of names; one not on it is not detected, and Ludoris then treats
  the game as having none once its files are checked.
- Recordings can be combined only within one setup, and which part of a game (menu, city, fight) a recording covers is
  not known. Leave a recording out of the analysis if it does not stand for normal play.
- While the system flow's pulses are moving and in view, Ludoris uses about 1 to 1.5 % of one processor core. They
  stop when the drawing is scrolled away or another window is in front.
- The drawing is a picture of the parts Windows reports, not of the real layout: positions, cable routes and sizes are
  schematic. The power supply, case and cooling are not reported, and memory bandwidth is not measured.
- Engine thread roles rest on the names engines give threads, which change between versions; they are labelled
  "Possible" and have not been confirmed against a real game.
- "Watch for game launches" is off by default. When on, recording starts a few seconds after the game, covers one
  recording per launch up to the time limit, states no test conditions, and needs Ludoris running in the tray.
- The optional in-game readout cannot appear over a game in exclusive fullscreen; use borderless or windowed mode. Its
  numbers cover the last second of frames received from the collector, so they trail the game slightly, and they show a
  dash when no frames are arriving.
- A window over a game can change how Windows presents it, which can change latency and frame pacing. Recordings store
  whether the readout was on. In one test on the development PC the full-screen test renderer stayed in independent flip
  with the readout shown; other games, graphics cards and displays may differ. It has not been tried with a real game or
  with anti-cheat software.
- Estimates come only from measured or imported runs. There is no specification-based frame rate for unseen hardware.
- Game settings are read, never written: Unreal and Unity locations, a short table of known games, a file found in a
  folder named after the game, or a file you choose. A game that keeps its settings under another name, in its install
  folder, in the registry (other than Unity) or in a binary or encrypted file is not found. A setting Ludoris does not
  recognize is not shown, and a settings file says what the game was asked to do, not what it did.
- "How this game works" is an estimate from outside. Ludoris does not read the running game's memory, so these stay
  unknown: what the game's own functions are called (except Unity and .NET code), what its data structures and
  algorithms are, how its own memory manager works inside, and what any thread does within a frame.
- Threads are not opened for games with anti-cheat evidence.
- Recordings of several hours have not been tried. Analysis time, memory and database size grow with their length.
- The detailed recording names libraries by their file name; one it does not know is shown as a library of the game or
  as other code. A loaded library was not necessarily used. Graphics memory moving between the card and the PC is not
  recorded.
- Busiest functions have names only for Unity IL2CPP games whose Deeper analysis read the same build of
  `GameAssembly.dll`; otherwise they are shown as addresses. A function the compiler merged into its caller is counted
  as the caller.
- NVIDIA graphics only for capture. Windows 11 x64 only.
- The package is unsigned.
