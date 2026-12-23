# Limitations

What this version cannot do, or has not been shown to do.

## Not yet validated
- **No real game has been recorded.** All capture validation used Ludoris's own test renderer (Direct3D 11, windowed).
  Vulkan, Direct3D 12, exclusive fullscreen, launchers, anti-cheat protected games and very long sessions in real games
  are untested.
- Tested on one PC: Ryzen 9 9950X, RTX 5090 (driver 621.47) with an AMD integrated GPU, Windows 11 Home build 26300.
  There was no clean-machine or second-GPU test.
- Capture overhead measured with the command-line tool was within the goals at the median, but the exact cost could not
  be separated from run-to-run noise on this PC. The same measurement with the window-based app open has not been run.
- The real taskbar tray interaction, a screen reader pass, window snapping and moving between monitors of different
  scaling were not checked by hand.

## By design or by platform
- Frame timing needs membership of **Performance Log Users** (or running elevated). Ludoris never elevates itself.
- Per-thread CPU scheduling, hard page faults and CPU sampling need Ludoris to be started elevated. Without that, the
  rules "one thread near a full core" and parts of storage-stall detection report that they could not be checked.
- Shader compilation stalls cannot be detected: there is no supported source for pipeline-creation events.
- Video memory pressure is never asserted: eviction and residency data are not available.
- Frame-generation frames cannot be classified with PresentMon 2.6.1.
- Board-level GPU sensors (power, temperature, clocks) describe the whole card, not only the game.
- The memory channel mode cannot be verified, so it is shown as unknown.
- Launchers are not followed: choose the game's own program, not the launcher.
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
- Game settings are what you type in; Ludoris does not read or write them.
- NVIDIA graphics only for capture. Windows 11 x64 only.
- The package is unsigned.
