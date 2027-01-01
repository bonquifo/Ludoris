# Command line (`ludoris-cli.exe`)

The same services as the app, for scripts and troubleshooting. Machine-readable JSON goes to standard output;
progress and hints go to standard error. Ludoris never starts a game.

Global options: `--data-dir <dir>` (another data folder; default `%LOCALAPPDATA%\Ludoris`), `--verbose`, `--version`.

Exit codes: 0 ok, 1 internal error, 2 usage or validation error, 3 unavailable (capability or permission),
4 input/output or collection error, 5 canceled.

## Example

```
ludoris-cli games add "D:\Games\Example\example.exe" --consent-save-path
ludoris-cli capture preflight --game <game id>
ludoris-cli capture start --game <game id> --route "bridge loop"     then start the game yourself
ludoris-cli sessions list --game <game id>
ludoris-cli sessions analyze <session id>
ludoris-cli sessions export <session id> --out report.html --format html
```

Every command and its options, as printed by `--help`:

## doctor

```
Report build, OS and privilege facts used by capability probing.

ludoris-cli doctor [OPTIONS]

          --idle-check        Also list this process's threads and whether any capture is
                              active
```

## hardware

```
Hardware inventory, GPU adapters and capability probing (read-only).

ludoris-cli hardware [OPTIONS] SUBCOMMAND


SUBCOMMANDS:
  snapshot                    Collect a hardware snapshot now and print it as JSON (nothing is
                              stored).
  adapters                    List graphics adapters with their stable keys and NVML mapping
                              quality.
  capabilities                Probe every capability once and print its status, reason and
                              remediation.
  explain                     Explain in plain language why a capability is unavailable and
                              what the user can do.
  save                        Collect a hardware snapshot and store it (snapshots are immutable
                              once stored).
  snapshots                   List stored hardware snapshots (newest first), or show one.
  choose                      Choose the graphics adapter used for capture (stored as a
                              preference); `--clear` returns to automatic.
```

## hardware snapshot

```
Collect a hardware snapshot now and print it as JSON (nothing is stored).

ludoris-cli hardware snapshot [OPTIONS]

          --game-path TEXT    Map storage for the volume holding this path instead of all fixed
                              volumes.
          --adapter TEXT      Adapter key (pci:0000:01:00.0) to mark as selected for capture.
```

## hardware adapters

```
List graphics adapters with their stable keys and NVML mapping quality.

ludoris-cli hardware adapters [OPTIONS]

          --adapter TEXT      Adapter key to mark as selected for capture.
```

## hardware capabilities

```
Probe every capability once and print its status, reason and remediation.

ludoris-cli hardware capabilities [OPTIONS]


```

## hardware explain

```
Explain in plain language why a capability is unavailable and what the user can
do.

ludoris-cli hardware explain [OPTIONS] capability_id

POSITIONALS:
  capability_id TEXT REQUIRED Capability id, e.g. etw.realtime_rights

```

## hardware save

```
Collect a hardware snapshot and store it (snapshots are immutable once stored).

ludoris-cli hardware save [OPTIONS]

          --game-path TEXT    Map storage for the volume holding this path instead of all fixed
                              volumes.
```

## hardware snapshots

```
List stored hardware snapshots (newest first), or show one.

ludoris-cli hardware snapshots [OPTIONS]

          --id TEXT           Show this snapshot in full
          --page-size INT     Items per page (1-100)
          --cursor TEXT       Cursor from a previous page
```

## hardware choose

```
Choose the graphics adapter used for capture (stored as a preference); `--clear`
returns to automatic.

ludoris-cli hardware choose [OPTIONS]

          --adapter TEXT      Adapter key from `hardware adapters` (e.g. pci:0000:01:00.0)
          --clear             Use automatic selection
```

## hardware diagram

```
Print the parts of this PC and their connections, as the drawing shows them.


ludoris-cli hardware diagram [OPTIONS]


          --game-path TEXT    Mark the drive holding this program.
```

## games

```
Manage the game profiles in your library (game folders are only ever read).


ludoris-cli games [OPTIONS] SUBCOMMAND



SUBCOMMANDS:
  add                         Add a game by its program (.exe) or by a folder that contains it.
  list                        List games (paged).
  info                        Show one game profile.
  settings                    Show what the game's, Windows' and the driver's settings say now
                              (read-only).
  traits                      What inspection and recordings show about how the game works.
  analysis                    Show what all of a game's recordings say: verdict, numbers,
                              strengths and weaknesses.
  flow                        Show how work moved through the PC over all of a game's
                              recordings.
  engine                      Show what a Unity or Unreal game's files and log say about how it
                              works.
  identify                    Find the game's official title and launcher again (read-only).
  protection                  Show the anti-cheat found for a game and what careful mode turns
                              off.
  set-launcher                Set the launcher shown for a game: an id, none, or auto to detect
                              it.
  rename                      Rename a game profile.
  relocate                    Point a game profile at a moved or reinstalled program.
  remove                      Remove a game profile (never touches the game's files).
  set-art                     Use a PNG or JPEG (10 MiB max) as the game's artwork.
  validate                    Check whether the saved program file is still present and
                              unchanged.
  evidence                    Show the stored static evidence for a game's latest inspection.
```

## games add

```
Add a game by its program (.exe) or by a folder that contains it.

ludoris-cli games add [OPTIONS] path

POSITIONALS:
  path TEXT REQUIRED          Program (.exe) or game folder

          --title TEXT        Display name (default: file or folder name)
          --exe TEXT          Program inside the folder to use when several candidates exist
          --consent-save-path Allow Ludoris to remember the file path (otherwise only a file
                              fingerprint is stored)
```

## games list

```
List games (paged).

ludoris-cli games list [OPTIONS]

          --search TEXT       Filter by name
          --sort TEXT         recent_activity | name | avg_fps | one_pct_low | last_capture
          --filter TEXT       all | with_reports | inspected | added_only | missing
          --page-size INT     Items per page (1-200)
          --cursor TEXT       Cursor from a previous page
```

## games info

```
Show one game profile.

ludoris-cli games info [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED

```

## games rename

```
Rename a game profile.

ludoris-cli games rename [OPTIONS] id name

POSITIONALS:
  id TEXT REQUIRED
  name TEXT REQUIRED

```

## games relocate

```
Point a game profile at a moved or reinstalled program.

ludoris-cli games relocate [OPTIONS] id path

POSITIONALS:
  id TEXT REQUIRED
  path TEXT REQUIRED

          --consent-save-path Allow Ludoris to remember the new path
```

## games remove

```
Remove a game profile (never touches the game's files).

ludoris-cli games remove [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED

          --retention TEXT    keep_reports (archive the profile, keep its reports) | delete_all
                              (delete profile, reports and captured data)
          --confirm           Required for delete_all
```

## games set-art

```
Use a PNG or JPEG (10 MiB max) as the game's artwork.

ludoris-cli games set-art [OPTIONS] id image

POSITIONALS:
  id TEXT REQUIRED
  image TEXT REQUIRED

```

## games validate

```
Check whether the saved program file is still present and unchanged.

ludoris-cli games validate [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED

```

## games evidence

```
Show the stored static evidence for a game's latest inspection.

ludoris-cli games evidence [OPTIONS] game

POSITIONALS:
  game TEXT REQUIRED          Game id

          --subsystem TEXT    Only this area (e.g. graphics_api, engine, upscaler)
```

## inspect

```
Statically inspect a game's program file and folder (read-only; the game is
never started).

ludoris-cli inspect [OPTIONS]

          --game TEXT REQUIRED
                              Game id (see `games list`)
          --path TEXT         Program to inspect when the game's path was not saved
          --no-hash           Skip the SHA-256 of the program (builds are then matched by size
                              and time)
          --no-folder-scan    Do not enumerate the install folder
          --deep              Also run the optional offline deep analysis (requires
                              --confirm-authorized)
          --confirm-authorized
                              Confirm you are authorized to analyze this build in depth
```

With `--deep`, Unity and .NET games have their own code read by the shipped copy of REA; other programs are read with
Ghidra: the folder saved in Preferences, else `GHIDRA_INSTALL_DIR`, else the copy that comes with Ludoris; Java likewise: saved, else included, else `JAVA_HOME`. It refuses while the game is running.
Game code results are evidence rows with `source` = `game_code`; `peField` says how the call is reached (`per_frame`,
`per_frame_named` or `call`) and `observed` holds the chain of calls. `data.inspection.facts.deep` says what was read.

## capture

```
Record a gameplay session of a game you start yourself.

ludoris-cli capture [OPTIONS] SUBCOMMAND


SUBCOMMANDS:
  preflight                   Check whether a capture could start now. Starts and launches
                              nothing.
  start                       Arm a capture and wait for the game; Ctrl+C stops and saves. The
                              game is never launched by Ludoris.
```

## capture preflight

```
Check whether a capture could start now. Starts and launches nothing.

ludoris-cli capture preflight [OPTIONS]

          --game TEXT REQUIRED
                              Game id (see `games list`)
          --adapter TEXT      Adapter key (see `hardware adapters`); default: your choice, else
                              the only NVIDIA card
          --attach-pid INT    Capture an already running process (its program file must be the
                              game's)
          --route TEXT        Route/scenario name used to match comparable sessions
          --route-notes TEXT  Free-text notes about the route
          --conditions TEXT   Test conditions as JSON text, or @file.json
          --arm-timeout INT   Seconds to wait for the game to start (5-3600)
          --limit-seconds INT Recording limit in seconds (5-7200)
          --spool-max-mb INT  Capture storage cap in MiB (8-4096)
          --interval-ms INT   Sensor interval in milliseconds (250-10000)
          --retain-raw        Keep the raw PresentMon CSV as an artifact
          --detailed          Also run the opt-in detailed ETW trace (needs
                              --accept-system-trace)
          --accept-system-trace
                              Accept that ETW listens system-wide and is filtered to the game
                              in memory
```

## capture start

```
Arm a capture and wait for the game; Ctrl+C stops and saves. The game is never
launched by Ludoris.

ludoris-cli capture start [OPTIONS]

          --game TEXT REQUIRED
                              Game id (see `games list`)
          --adapter TEXT      Adapter key (see `hardware adapters`); default: your choice, else
                              the only NVIDIA card
          --attach-pid INT    Capture an already running process (its program file must be the
                              game's)
          --route TEXT        Route/scenario name used to match comparable sessions
          --route-notes TEXT  Free-text notes about the route
          --conditions TEXT   Test conditions as JSON text, or @file.json
          --arm-timeout INT   Seconds to wait for the game to start (5-3600)
          --limit-seconds INT Recording limit in seconds (5-7200)
          --spool-max-mb INT  Capture storage cap in MiB (8-4096)
          --interval-ms INT   Sensor interval in milliseconds (250-10000)
          --retain-raw        Keep the raw PresentMon CSV as an artifact
          --detailed          Also run the opt-in detailed ETW trace (needs
                              --accept-system-trace)
          --accept-system-trace
                              Accept that ETW listens system-wide and is filtered to the game
                              in memory
```

## sessions

```
List, show and recover recorded sessions.


ludoris-cli sessions [OPTIONS] SUBCOMMAND



SUBCOMMANDS:
  list                        List the recorded sessions of a game (newest first).
  show                        Show one session with its stream and sensor counts.
  crosscheck                  Compare a session's frame statistics with a PresentMon or
                              FrameView CSV log you recorded yourself (read-only, offline).
  recover                     Reconcile leftover capture staging after a crash; with an id,
                              finalize that interrupted session as partial.
  analyze                     Compute frame statistics, hitches and findings for a finished
                              session.
  metrics                     Show the frame statistics of a finished session (computed, not
                              stored).
  model                       Show the time per frame each part took, stretch by stretch.
  findings                    Show the stored findings of an analysed session.
  evidence                    Show every stored evidence item of an analysed session.
  settings                    Show the settings recorded when a session began.
  facts                       Show what a session observed besides frames and sensor values.
  timeline                    Frame times (min/max/mean buckets) and sensor channels on the
                              session clock.
  flow                        Show how a recording's work moved through the PC: numbers per
                              part, and what set the pace.
  include                     Count a recording in its game's analysis (yes), or leave it out
                              (no).
  explain                     Show one finding with its full evidence chain.
  delete                      Delete a recorded session, its analysis and its owned files.
  export                      Export a session report (JSON, CSV or HTML), redacted by default.
  retest-plan                 What to keep the same and what to change for a meaningful retest.
```

## sessions list

```
List the recorded sessions of a game (newest first).

ludoris-cli sessions list [OPTIONS]

          --game TEXT REQUIRED
                              Game id
```

## sessions show

```
Show one session with its stream and sensor counts.

ludoris-cli sessions show [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions crosscheck

```
Compare a session's frame statistics with a PresentMon or FrameView CSV log you
recorded yourself (read-only, offline).

ludoris-cli sessions crosscheck [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

          --external TEXT REQUIRED
                              PresentMon or FrameView per-frame CSV log (never copied or
                              stored)
          --pid UINT          Process id of the stream to use in the external log (default: the
                              stream with the most presents)
          --swapchain-key TEXT
                              Swap-chain key of the Ludoris stream to use (default: the busiest
                              stream of each domain)
```

## sessions recover

```
Reconcile leftover capture staging after a crash; with an id, finalize that
interrupted session as partial.

ludoris-cli sessions recover [OPTIONS] [id]

POSITIONALS:
  id TEXT                     Interrupted session id (omit to only reconcile)

```

## sessions analyze

```
Compute frame statistics, hitches and findings for a finished session.

ludoris-cli sessions analyze [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions metrics

```
Show the frame statistics of a finished session (computed, not stored).

ludoris-cli sessions metrics [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions model

```
Show the time per frame each part took, stretch by stretch.

ludoris-cli sessions model [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions findings

```
Show the stored findings of an analysed session.

ludoris-cli sessions findings [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions evidence

```
Show every stored evidence item of an analysed session.

ludoris-cli sessions evidence [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## sessions timeline

```
Frame times (min/max/mean buckets) and sensor channels on the session clock.

ludoris-cli sessions timeline [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

          --buckets INT       Number of frame-time buckets (1-10000)
          --from FLOAT        Start of the range in seconds on the session clock
          --to FLOAT          End of the range in seconds
          --channel TEXT      Only sensor metrics starting with this text
```

## sessions explain

```
Show one finding with its full evidence chain.

ludoris-cli sessions explain [OPTIONS] finding

POSITIONALS:
  finding TEXT REQUIRED       Finding id (see `sessions findings`)

```

## games identify

```
Find the game's official title and launcher again (read-only).


ludoris-cli games identify [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED

```

## games set-launcher

```
Set the launcher shown for a game: an id, none, or auto to detect it.


ludoris-cli games set-launcher [OPTIONS] id launcher


POSITIONALS:
  id TEXT REQUIRED
  launcher TEXT REQUIRED

```

## games protection

```
Show the anti-cheat found for a game and what careful mode turns off.


ludoris-cli games protection [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED

```

## games analysis

```
Show what all of a game's recordings say: verdict, numbers, strengths and
weaknesses.


ludoris-cli games analysis [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED

          --setup TEXT        current (default), all, or the number of a setup from the
                              analysis
```

The output includes `summary`: the limit and goal, steadiness, what the PC can do, each part's state and rating checks,
the same as at the top of the game page.

## games flow

```
Show how work moved through the PC over all of a game's recordings.


ludoris-cli games flow [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED

          --setup TEXT        current (default), all, or the number of a setup from the
                              analysis
```

## games engine

```
Show what a Unity or Unreal game's files and log say about how it works.


ludoris-cli games engine [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED

```

## games settings

```
Show what the game's, Windows' and the driver's settings say now (read-only).

ludoris-cli games settings [OPTIONS] id

          --file TEXT         Also read this settings file of the game, and remember it
          --forget-file       Stop reading the settings file chosen earlier
```

## games traits

```
What inspection and recordings show about how the game works.

ludoris-cli games traits [OPTIONS] id

          --build TEXT        Use the recordings of this build instead of the newest
```

`data.items` holds one entry for each question, with `confidence`, the sentence, what it rests on (`evidence`), what
speaks against it, and the guided experiment that would settle it.

## sessions settings

The settings recorded when a session began, with the places where two sources disagree.

## sessions facts

What a session observed besides frames and sensor values: threads, the screen mode, shader cache sizes and settings.

## sessions flow

```
Show how a recording's work moved through the PC: numbers per part, and what set
the pace.


ludoris-cli sessions flow [OPTIONS] id


POSITIONALS:
  id TEXT REQUIRED            Session id

          --from FLOAT Needs: --to Excludes: --finding --slowest
                              Start of the range in seconds on the session clock
          --to FLOAT Needs: --from
                              End of the range in seconds
          --slowest Excludes: --finding --from
                              Only the seconds holding the slowest frames
          --finding TEXT Excludes: --from --slowest
                              Only while this rule applied, for example D06
```

## sessions include

```
Count a recording in its game's analysis (yes), or leave it out (no).


ludoris-cli sessions include [OPTIONS] id answer


POSITIONALS:
  id TEXT REQUIRED            Session id
  answer TEXT:{yes,no} REQUIRED
                              yes or no

```

## experiments

```
Find out one thing: record, change one setting yourself, record again.

ludoris-cli experiments kinds
ludoris-cli experiments list game
ludoris-cli experiments start game kind --first SESSION
ludoris-cli experiments finish id --second SESSION
ludoris-cli experiments remove id
```

`finish` fails, naming the differences, when more than the named thing changed. `compare` also lists the game, Windows
and driver settings that differ between the two sessions (`settingChanges`).

## sessions delete

```
Delete a recorded session, its analysis and its owned files.

ludoris-cli sessions delete [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

          --yes               Confirm the deletion (it cannot be undone)
```

## sessions export

```
Export a session report (JSON, CSV or HTML), redacted by default.

ludoris-cli sessions export [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

          --out TEXT REQUIRED Write the result to this new file
          --format TEXT REQUIRED
                              json | csv | html
          --include-paths     Keep file paths in the export (off by default)
```

## sessions retest-plan

```
What to keep the same and what to change for a meaningful retest.

ludoris-cli sessions retest-plan [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

```

## compare

```
Compare two recorded sessions of the same game.

ludoris-cli compare [OPTIONS]

          --baseline TEXT REQUIRED
                              Session id to compare against
          --candidate TEXT REQUIRED
                              Session id being compared
          --out TEXT          Write the result to this new file
          --format TEXT       json | csv | html
          --include-paths     Keep file paths in the export (off by default)
```

## estimate

```
Answer a what-if from measured runs, or say which evidence is missing.

ludoris-cli estimate [OPTIONS] [SUBCOMMAND]

          --config TEXT       Requested setup as JSON or @file: {"game": id,
                              "baselineSession"?, "hardware"?, "method"?}
          --conditions TEXT   Target test conditions as JSON or @file
          --target-fps FLOAT  Frame rate you would like to reach
          --out TEXT          Write the result to this new file
          --format TEXT       json | csv | html
          --include-paths     Keep file paths in the export (off by default)

SUBCOMMANDS:
  show                        Show a stored estimate.
  reproduce                   Recompute a stored estimate from its source runs and compare.
```

## estimate show

```
Show a stored estimate.

ludoris-cli estimate show [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Estimate id

```

## estimate reproduce

```
Recompute a stored estimate from its source runs and compare.

ludoris-cli estimate reproduce [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Estimate id

```

## references

```
Runs that can serve as references, and portable reference records.

ludoris-cli references [OPTIONS] SUBCOMMAND


SUBCOMMANDS:
  list                        List references for a session, or all finished runs of a game.
  export                      Write one session as a redacted ludoris.reference/1.0 record.
```

## references list

```
List references for a session, or all finished runs of a game.

ludoris-cli references list [OPTIONS]

          --target TEXT       Session to find comparable runs for
          --game TEXT         Game id
```

## references export

```
Write one session as a redacted ludoris.reference/1.0 record.

ludoris-cli references export [OPTIONS] id

POSITIONALS:
  id TEXT REQUIRED            Session id

          --out TEXT REQUIRED New file to write
          --include-paths     Keep file paths in the export (off by default)
```

## import

```
Import a reference record or a session report (stored as imported, unverified).

ludoris-cli import [OPTIONS]

          --file TEXT REQUIRED
                              The JSON file to import
          --game TEXT         Attach to this game instead of matching by build
```

## prefs

```
View and change validated preferences.

ludoris-cli prefs [OPTIONS] SUBCOMMAND


SUBCOMMANDS:
  list                        List every preference with its value and default.
  get                         Show one preference.
  set                         Change a preference (use 'none' to clear a nullable one).
  reset                       Restore a preference to its default.
```

## prefs list

```
List every preference with its value and default.

ludoris-cli prefs list [OPTIONS]


```

## prefs get

```
Show one preference.

ludoris-cli prefs get [OPTIONS] key

POSITIONALS:
  key TEXT REQUIRED

```

## prefs set

```
Change a preference (use 'none' to clear a nullable one).

ludoris-cli prefs set [OPTIONS] key value

POSITIONALS:
  key TEXT REQUIRED
  value TEXT REQUIRED

```

## prefs reset

```
Restore a preference to its default.

ludoris-cli prefs reset [OPTIONS] key

POSITIONALS:
  key TEXT REQUIRED

```

## maintenance

```
Inspect, clean and verify the local data store.

ludoris-cli maintenance [OPTIONS] SUBCOMMAND


SUBCOMMANDS:
  usage                       Show disk usage per data category.
  purge                       Delete Ludoris-owned data (dry run unless --confirm).
  check                       Verify database integrity, foreign keys and artifact checksums.
  recover                     Recover from an interrupted run: mark stale captures interrupted
                              and find orphan files.
```

## maintenance usage

```
Show disk usage per data category.

ludoris-cli maintenance usage [OPTIONS]


```

## maintenance purge

```
Delete Ludoris-owned data (dry run unless --confirm).

ludoris-cli maintenance purge [OPTIONS] scope

POSITIONALS:
  scope TEXT REQUIRED         cache | tmp | logs | staging | exports | sessions | everything

          --confirm           Actually delete; without it only counts are reported
```

## maintenance check

```
Verify database integrity, foreign keys and artifact checksums.

ludoris-cli maintenance check [OPTIONS]


```

## maintenance recover

```
Recover from an interrupted run: mark stale captures interrupted and find orphan
files.

ludoris-cli maintenance recover [OPTIONS]

          --remove-orphans    Delete orphaned staging/committed folders that no session refers
                              to
```
