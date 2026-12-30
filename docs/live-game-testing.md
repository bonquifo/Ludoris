# Testing Ludoris with your own games

Ludoris has only ever recorded its own test renderer. Your games are the first real test.

## Before you start
- Ludoris does not inject into games, hook them, read their memory or draw over them. It reads Windows frame-timing
  events through PresentMon and hardware counters from Windows and the NVIDIA driver. It has **not** been tried with any
  anti-cheat system; for online or anti-cheat protected games, decide for yourself, and start with single-player games.
- The first start of this version upgrades your Ludoris database, and an older version cannot open it afterwards. To be
  able to go back, quit Ludoris and copy `%LOCALAPPDATA%\Ludoris` first.
- Check that `ludoris-cli.exe doctor` runs and that the capture screen does not show limited mode.

## Suggested order
1. A single-player Direct3D 12 or Direct3D 11 game, borderless window, 3 to 5 minutes.
2. The same route again (same settings). The two reports should be close; how far apart they are is your noise level.
3. Lower only the render scale and run the route again. Open the retest comparison.
4. A Vulkan game, if you have one; an exclusive-fullscreen game; a game with frame generation switched on.

Then try automatic recording: turn on **Preferences → Watch for game launches**, close the window and start a game.

Then try the in-game readout: turn on **Preferences → In-game readout** and record a game in borderless mode. Check
first that the game's rules allow third-party windows on top, especially with anti-cheat.

## What to check
- With the readout on: is it in the chosen corner, do clicks and keys still reach the game, and does the game feel the
  same as without it?
- With watching on: did the recording start without you doing anything, and stop when you quit the game?
- Did the capture find the game without help? (A launcher that starts another program needs the real program chosen.)
- Is the average frame rate close to the game's own counter or the NVIDIA overlay? Small differences are normal; note
  large ones. You can also record a FrameView or PresentMon log at the same time and run
  `ludoris-cli sessions crosscheck <session id> --external <log.csv>`.
- Any stutter, focus change, window or sound from Ludoris while playing?
- Did the report and findings make sense?

## Settings and "How this game works"
These are new and have not been run at all, so expect problems.

- On the game's **Settings** tab, do **Settings now** lines match the game's options screen? Ludoris looks for the file in folders
  named after the game; check the name it says it found, and choose the file yourself if it is wrong or missing.
- Record a session, then open **How this game works**. Which items are wrong, and which "Why?" lines do not support
  their item?
- Is the frame rate the readout and report show as "reaching the screen" close to the NVIDIA overlay, with frame
  generation on and off?
- Run one guided experiment (the frame rate limit is the quickest) and check the verdict against what you saw.
- One recording of a game with anti-cheat: the report should say threads were not sampled.

## The game page, the drawing and the game analysis
New in this version and never seen with a real game.

1. **My games**: are your games' titles and launchers right? Is any cover picture wrong?
2. A game with anti-cheat, if you have one: its page should say careful mode applies and name the product, and the
   in-game readout should not appear.
3. **My hardware**: does the drawing match this PC (memory slots used, graphics cards, drives, screens and their
   ports)?
4. Record one game, then open the report: does **System flow** match what you saw (which part was busy, where it
   stuttered)?
5. Record the same game twice more (at least 2 minutes each), then open its **Overview**: are the verdict, strengths
   and weaknesses fair? Are the recordings you expect counted, and are the others listed as left out?
6. A Unity game and an Unreal game: check the engine facts, the thread roles (only without anti-cheat) and, for a game
   with NVIDIA Reflex, the PC Latency figures.

## Deeper analysis
With the game closed, try **Deeper analysis…** on one Unity Mono game, one Unity IL2CPP game and one Unreal game (the
last uses the included Ghidra and takes much longer; a large game may run past the 15-minute limit). Check the game's licence terms first if that matters to you. Note:

- the engine and its version, if you know them;
- what was found, the coverage line under "Structure and evidence", and how long it took;
- whether the plain sentences were right, understandable and useful.

Keep what a real game's analysis shows to yourself unless you choose to share it; it is never part of this repository.

## Reporting back
On the recording, choose **… → Export** and save it as JSON (leave "Include file paths in exports" off). The export removes paths and
your user and computer names; still read it before sharing. Note the game, what you saw, and what you expected.

A log that helps with problems: `ludoris-cli.exe capture preflight --game <id>` (ids from `ludoris-cli.exe games list`).
