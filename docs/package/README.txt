Ludoris 0.1.0 (portable, unsigned)

Ludoris records how a PC game you start yourself performs, and explains what held it back, using only measurements
made on your PC. Nothing is uploaded and nothing about your game, driver or Windows settings is changed.

Start:   ludoris.exe
Guide:   docs\user-guide.md          Command line: docs\cli.md
Limits:  docs\LIMITATIONS.md         Testing your games: docs\live-game-testing.md
Licences: docs\THIRD_PARTY_NOTICES.txt

Before the first recording
  - Windows 11 x64 with an NVIDIA graphics card and a current driver.
  - Your Windows account needs to be in the "Performance Log Users" group (then sign out and in). Without it Ludoris
    cannot read frame timing and says so.

To record automatically, turn on Preferences -> "Watch for game launches" (off by default). Ludoris then waits in the
system tray and records a game from your library when it starts.

While watching, Ludoris also asks whether to add a full-screen program that is not in your library; nothing is added
unless you say so. On "Add a game", "Running programs" lists what is open so you can pick a game from it.

A game's profile shows the settings Ludoris can read from the game, Windows and the NVIDIA driver (it never changes
them), and "How this game works" puts what the files and your recordings show into one page, with how sure each item is.

Preferences -> "In-game readout" (off by default) shows the frame rate, frame time and recording time in a corner of the
game while recording. It does not appear over exclusive fullscreen.

"Deeper analysis" on a game's profile reads the game's code files while the game is closed. For Unity and .NET games
it uses REA (collectors\REA, with Node.js). REA is a tool made for AI agents; Ludoris uses only its two file readers,
with no agent, no AI model and no network.
Other games are read with Ghidra on Java (collectors\Ghidra and collectors\Java), which come with Ludoris. Ghidra leaves
empty ".lock" files in its own folder; that is normal.

The package is not code-signed, so Windows SmartScreen may warn when you first run it.

Your data is stored in %LOCALAPPDATA%\Ludoris. To uninstall, turn "Start with Windows" off if you turned it on, delete
this folder, and delete %LOCALAPPDATA%\Ludoris if you want the recordings gone too.
