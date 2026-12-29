# Architecture

C++20, MSVC, CMake with vcpkg. One process (the app or the command line) plus PresentMon as a child process during a
capture, and Node.js running REA during a deeper analysis. No service, driver, network access or AI/ML at run time.

## Modules (`src\`, each a static library `ludoris_<name>`)

| Module | Responsibility |
| --- | --- |
| `domain` | Plain data types, `Result<T>`, the metric registry, test conditions. No Windows code. |
| `platform` | Thin Windows helpers: paths and text, hashing, ids, clock, registry autostart. |
| `storage` | SQLite (WAL) behind one locked connection, migrations, profiles, preferences, data-folder ownership, redaction. |
| `inventory` | Read-only hardware and capability probing (DXGI, SMBIOS, NVML, storage, trust checks). |
| `inspection` | Read-only PE and folder inspection, and the deeper analysis of a build you authorize: game code through REA (`rea\`, `gamecode\`), other programs through Ghidra. |
| `capture` | `CaptureService`: waits for the chosen program, records frames (PresentMon), sensors and optional ETW detail, spools to disk, finalizes into the store. Never launches or touches the target. |
| `analysis` | Frame metrics, hitches, sensor windows, diagnostic rules, comparison, prediction, report export, external-log cross-check. |
| `application` | View models for each screen. No Qt, so they are unit tested directly. |
| `cli` | `ludoris-cli.exe` over the services. |
| `desktop` | `ludoris.exe` (Qt 6 Widgets). Draws view models; calls services on one worker thread; never runs SQL, parses CSV or calls vendor code. |

The backend (everything except `application` and `desktop`) was built and gated first; a CMake check fails the build if
a backend target links Qt when the desktop is off.

## Capture, end to end
1. The player arms: preflight (read-only checks), hardware snapshot, session row, staging directory.
2. The service watches for the program (by file identity), then binds to that process.
3. Frame and sensor records are spooled to disk on a session clock; status is published at most four times a second.
4. On stop, game exit or a limit, providers stop and the spool is finalized into the database in one transaction.
5. After a crash, `reconcileStaging` marks or recovers what was left.

States: idle, preflight, armed, recording, stopping, finalizing, then completed, canceled, discarded, failed or
interrupted.

## Deeper analysis
`application::makeDeepAnalyzer` gives the desktop app and the command line the same analyzer. It refuses while the game
runs, then picks a reader from the files beside the program:

1. Unity Mono or .NET: each game assembly goes through `rea inspect-managed-members`.
2. Unity IL2CPP: `rea inspect-il2cpp-metadata` names the functions; Ludoris itself reads the direct calls and jumps in
   `GameAssembly.dll`, within the function bounds of its unwind table.
3. Anything else: Ghidra, on Java. Both ship in `collectors\`; a folder chosen in Preferences wins.

REA's report is parsed while it arrives, turned into a call graph, matched against `rules\code_rules.json` and stored
as `game_code` evidence rows. The plain sentences on the structure page are made from stored rows when the page is shown
(`application\code_explain.cpp`), so better wording reaches old inspections.

## Settings and "How this game works"
`inspection\settings` reads a game's own settings file, a fixed list of Windows graphics settings and the NVIDIA driver
profile, all read-only and only for recognized keys. `application\settings_capture` records them with each session as
`settings_game`, `settings_system` and `conditions_detected` facts.

Observations other than frames and sensor values (threads, screen mode, shader cache growth, settings, what a detailed
recording saw) are **facts**: capture events `fact:<kind>` that the finalizer stores in `session_facts`.
Deeper analysis of a Unity IL2CPP game also writes its function names by address to `cache\il2cpp\`, keyed by the size
and change time of `GameAssembly.dll`; a detailed recording stores the same key with its busiest sampled offsets.

`analysis\traits` is a pure function from inspection evidence, facts, metrics and finished experiments to a fixed list of
items, each with a confidence and what it rests on. `application\traits_explain` gathers its inputs, and
`application\experiments` refuses a comparison in which more than the named setting changed.

## Data
`%LOCALAPPDATA%\Ludoris` (or `--data-dir`): `db`, `sessions` (staging and committed), `artwork`, `cache`, `logs`, `tmp`,
`exports`. Deletion goes only through paths proven to be inside that folder. Missing values are stored as null with a
status, never as zero.

## Desktop
`AppController` (store, hardware service, worker pool) and `CaptureController` (the single capture, its waiter thread)
outlive `MainWindow`. Screens derive from `Page` and ask for navigation with a `Destination`; `MainWindow::go` is the
only place that switches screens. `Tray` shows the capture state and never opens by itself.

## Tests
CTest labels per module; fakes exist only under `tests\`, behind the provider and probe interfaces. Real-capture tests
use `ludoris-test-renderer.exe`, a small Direct3D 11 program with known timing. Game code tests use a Unity project
in `tests\fixtures\unity`, built by `tools\build-unity-fixture.ps1`; its builds are read, never started. Scripts: `tools\test.ps1`, `e2e.ps1`,
`overhead.ps1`, `ui-lifecycle.ps1`, `package.ps1`, `smoke.ps1`.
