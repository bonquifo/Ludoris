# Plan: game page, game analysis, launchers, anti-cheat check, Unity and Unreal insight, 3D PC model and system flow

Prepared 2026-12-30 in a planning session (Opus 5.5) for an implementing session (Sonnet). Nothing in this plan is
implemented yet. Progress goes in `IMPLEMENTATION_STATUS.md`, not here.

**Goal.** Make each game feel like one place: its official title and launcher on the card, and one game page with
everything about it (recordings, estimates, how it works, files, settings). Make Sessions a list of recent recordings
from every game. Before anything touches a running game, Ludoris knows whether the game uses anti-cheat software and
avoids the few things that software might object to. My hardware gains a 3D model of the player's PC. The game page
reuses that model to show how data and power moved through the PC and where the limit was, for one recording or for
all of them.

The game page's verdict, strengths and weaknesses come from **every** recording of the game. For Unity and Unreal
games, Ludoris learns the most it can from the outside.

**Authority.** The user's decisions in §2, then `CLAUDE.md`, the spec, `MASTER_PLAN.md`, `GAME_ANALYSIS_PLAN.md`,
`GAME_INSIGHT_PLAN.md`, then this plan. All standing rules still apply:
- at most two subagents;
- no elevation;
- never launch, inspect or capture a real game;
- no personal paths in the repo, and no result from a real game is ever committed;
- `check-placeholders` and `check-publish` before every push, and one commit and push per work package.

---

## 1. What the player gets

| Area | Today | After this plan |
|---|---|---|
| Card title | Folder name or program name ("PathOfExileSteam") | Official title ("Path of Exile 2"), from the launcher's own list of installed games |
| Launcher | Not shown or known | Shown under the title (Steam, Epic Games, GOG, Battle.net, EA app, Ubisoft Connect, Xbox app, Riot Client, Rockstar Games Launcher, Amazon Games, itch, or "No launcher") |
| Clicking a game | Side drawer with a few rows and buttons | A full game page with tabs: Overview, Sessions, Estimates, How it works, Files and code, Settings |
| Sessions in the navigation | One game's history (the last game opened) | Recent recordings from every game, newest first; opening one goes to that game's page at that recording |
| Game profile and Compare in the navigation | Separate screens tied to "the last game opened" | Inside the game page; removed from the navigation |
| Anti-cheat | Five file patterns in the game folder; only skips thread details; a game never inspected counts as "none" | Wider product list, plus a check when the game starts (what launched it, which anti-cheat services run). If anti-cheat is found or not yet checked, Ludoris turns off thread details and the in-game readout, and says why on screen. |
| My hardware | Text cards | A rotatable, lit 3D model of this PC (board, processor, memory slots, graphics cards, drives, displays and their cables). Clicking a part shows its card. |
| Game page, Overview | n/a | The same 3D model showing one recording: data moving disk → memory → processor → graphics card → display, how busy each part was, power where measured, and which part set the pace, taken from the findings |
| Card picture | Letters ("WI") unless the player chose a picture | The launcher's locally cached cover art; a picture the player chooses still wins |
| The game's verdict | Only per recording; the card shows the newest recording | A game analysis built from **every** recording of the game: a verdict, strengths and weaknesses, combined numbers, findings counted across recordings ("in 5 of 7"), a trend, and the 3D flow for all recordings together. Each recording keeps its own report. |
| Unity and Unreal games | Engine name, IL2CPP or Mono, a few files | The most Ludoris can learn from outside: engine version and build type, render pipeline, packages and engine modules compiled in, how assets are packed, engine thread roles (game thread, render thread, workers), garbage-collection and shader warm-up patterns, and per-frame game and render timing for games that report it. All of it within the anti-cheat rules. |

What stays true:
- The drawing and the flow show stored measurements and existing findings. They add no conclusions of their own.
- A missing value is a dash with a reason, never 0. Parts Windows cannot report (power supply, case, cooling) are
  either drawn as "not detectable" or left out. They are never guessed.
- Nothing new touches the running game. Every new source is a file, a registry value, a Windows list, or a driver
  query.

---

## 2. Decisions

### Asked by the user (2026-12-30)
1. The card shows the official game title, with its launcher underneath.
2. Clicking a game in My games opens a page holding all of the game's profile, settings and sessions.
3. Sessions lists recent sessions from any game. Clicking one opens that recording inside its game's page.
4. Detect anti-cheat software before analysis, so Ludoris turns off what is likely to trigger it.
5. My hardware shows a 2D or 3D diagram of the PC, built from the hardware information. It must be well drawn and
   match the app's style.
6. The game page includes that diagram, with a visual analysis of the flow of data and power and of where the
   bottlenecks are.
7. Plan first; another session implements.
8. *(Added later the same day.)* The game page's verdict and overall results use **all** recordings of the game,
   including the hardware flow and strengths and weaknesses. Each recording keeps its own analysis; the game analysis
   combines them.
9. *(Added later the same day.)* Engines differ in how much they show from the outside. For Unity and Unreal at least,
   learn the most possible, while still following the anti-cheat rules.

### Answered by the user (2026-12-30, second round). Q5 and Q6, for WP6.
- **Q5. Engine logs: yes, after the game closes.** Unity games write `Player.log` under `AppData\LocalLow\<company>\<product>`. Some Unreal games
  write `Saved\Logs\<project>.log` under `%LOCALAPPDATA%`. These logs name the graphics API and GPU in use, the engine
  version, job worker counts, memory set-up and shader problems.
  - *Approved:* after the game has closed, read the log once, read-only, and keep only recognized items. Never keep
    free text, paths, names or addresses.
  - This widens D-11 from settings files to logs.
- **Q6. Unity's saved settings in the registry: yes, read-only.** Unity games keep their settings (resolution, window mode, quality)
  under `HKCU\Software\<company>\<product>`.
  - *Approved:* read it read-only and keep only recognized keys, as for settings files.
  - This widens D-11 from files to that registry key.

### Answered by the user (2026-12-30). Q1 to Q4 are referred to by number in the WPs.
- **Q1. Launcher lists: yes, all of them.** To find the title and launcher, Ludoris reads, read-only, where each
  launcher keeps its own list:
  - Steam's manifests in the game's library folder;
  - Epic's manifests under ProgramData;
  - GOG's info file in the game folder;
  - Xbox's `MicrosoftGame.config` in the game folder;
  - Windows' list of installed programs, which covers Battle.net, EA, Ubisoft, Riot, Rockstar and Amazon.

  It keeps only the title, the launcher and the store id.
- **Q2. Cover art: yes.** When the player has not chosen a picture, the card uses the cover art the launcher already
  keeps on this PC. This starts with Steam's library cache; other launchers are used only where they keep plain image
  files with a known name. Nothing is downloaded.
- **Q3. In-game readout for anti-cheat games: off, allowed per game.** The readout is a see-through window on top of
  the game, and external cheat overlays look the same to anti-cheat software. So it is off for games in careful
  mode, and the player can turn it on for one game after a warning.
- **Q4. Drawing style: real 3D, drawn by Ludoris on Qt Widgets.**
  - The user first chose real 3D. A licence check followed:
    - Qt Quick 3D is offered only under GPLv3 or a commercial licence ("Qt Quick 3D is available under the
      commercial license from The Qt Company. In addition, it is available under the GNU General Public License,
      version 3.", doc.qt.io/qt-6/qtquick3d-index.html; Debian's `qt6-quick3d` copyright file lists `Files: *` as
      GPL-3+).
    - Using it would force Ludoris's releases to be GPLv3.
  - Asked again, the user chose a real, rotatable, lit 3D view rendered by Ludoris's own small renderer on
    **QRhiWidget**. QRhiWidget is part of Qt Widgets: LGPL, available since Qt 6.7, and Ludoris builds with Qt 6.12.1.
  - **Qt Quick 3D, QML and Qt Quick are not used.**

### Rule changes (recorded in `MASTER_PLAN.md` §3.3 when the WP lands)
- **D-13 (Q1):** Ludoris reads launchers' local lists of installed games and Windows' installed-programs list,
  read-only. It does this to name a game and its launcher, and stores only the title, the launcher id and the store
  id. D-2 stays: Ludoris still never follows a launcher's process to the game.
- **D-14 (user request 2):** a game page replaces the drawer (screen 18) and holds screens 04, 06, 09, 10, 11, 12, 15,
  16 and 17 as tabs and views inside it. Sessions lists recent recordings of all games. Screen 18's behaviour carries
  over: Escape and Back return focus to the same card. The handoff's SCREENS.md is not edited; the mapping is
  recorded in the user guide and in §3.3.
- **D-7 amendment (Q3):** the in-game readout is off for games in careful mode unless the player turns it on for
  that game.
- **D-15 (Q2):** a launcher's locally cached cover art may be shown on the card. It is copied into Ludoris's artwork
  folder the same way as a picture the player chooses. It is never committed or exported.
- No rule change for Q4. The 3D view is drawn inside Ludoris's own window with the graphics API Qt already uses, and
  nothing new touches the game.
- **D-16 (Q5):** after a game closes, Ludoris reads the engine's own log once, read-only, and keeps only
  recognized items.
- **D-11 extension (Q6):** Unity's settings key in `HKCU` is read like a settings file.
- No rule change for these WP6 sources:
  - Unreal's user `Engine.ini` and `Scalability.ini`, which sit in the same known folder as `GameUserSettings.ini`
    (already D-11);
  - pak and IoStore headers in the install folder (inspection scope);
  - PresentMon's extra columns (the same event stream).

### Design choices already made; do not reopen without new evidence
| Choice | Reason |
|---|---|
| Launcher names are text with a neutral icon, never brand logos | Logos are trademarks; text is clear and accessible |
| A name the player typed is never replaced by a found title | The player's choice wins (`title_source = player`) |
| "Not checked yet" counts as anti-cheat present (careful mode) | Fails safe: a game added a moment ago has not been inspected |
| No process or driver of an anti-cheat product is ever opened or queried; only names from Windows' lists are read | Reading names from the service list and process snapshot is what Task Manager does |
| The PC model (what is in the PC) is pure data in `application/`; layout and painting are in `desktop/` | Testable without Qt; the CLI can print it; one model serves both drawings |
| The flow view uses each recording's own stored hardware snapshot, not today's hardware | A recording describes the PC as it was |
| Findings are the only source of "bottleneck" marks | The diagram must not invent a second diagnosis |
| 3D with QRhiWidget and Ludoris's own renderer; no Qt Quick 3D or QML | Q4: Qt Quick 3D is GPLv3-only; QRhiWidget is LGPL and already in Qt Widgets |
| Shaders are compiled to `.qsb` at build time by `qsb` (from vcpkg's `qtshadertools`, a host tool). `qsb` and the shader tools never ship in the ZIP. | The `qsb` tool is GPLv3 and the runtime library is LGPL. Only Ludoris's own compiled shaders ship, as data. If the licence review in WP8 disagrees, bake shaders at runtime with the LGPL `QShaderBaker` instead. |
| The 3D view renders only on change: camera move, hover, or flow animation while visible. It releases its GPU resources when hidden. | No graphics-card work while the page is closed or the game runs |
| Text labels are a 2D layer painted with QPainter over the 3D view, at projected anchor points | Crisp text at every scaling, the same fonts as the app, and accessible |
| The game analysis combines recordings only within one **setup**: same build, same hardware, same stated settings, same kind of recording. Other setups are shown beside it, never averaged in. | Averaging a 1080p recording with a 4K one, or numbers from before and after a driver update, would describe neither |
| Combined average FPS is total frames ÷ total time. Combined percentiles and 1% low come from the summed frame-time histograms each recording already stores. | The mean of averages over-weights short recordings; summed histograms give exact pooling within 0.25 ms |
| The card's Avg FPS and 1% low become the game analysis numbers for the current setup; its "when · length" line still names the newest recording | The card and the game page must agree |
| The game analysis is computed when shown, from stored summaries, findings and facts, and kept in memory. Nothing derived is stored. | Same as `code_explain` and traits: better rules reach old recordings without a migration |
| Engine facts come from files, Windows' and PresentMon's event streams, and existing measurements. Ludoris never connects to an engine's profiler or trace port, never launches with arguments, and never reads game memory. | The standing rules; Unity's player connection and Unreal Insights both mean talking to the running game |

---

## 3. What was checked in the code (2026-12-30)

- **Card.** `src/desktop/library_delegates.cpp` paints the cover (287 px), the name, a "when · length" line, a rule,
  and the Avg FPS / 1% low cells. `kCardHeight = 460` (`library_delegates.h:19`). The list view's game column subline
  shows the settings or the program file name.
- **Title.** `ProfileService::add` (`src/storage/profile_service.cpp:231-267`) sets `display_name` to the chosen
  folder's name or the program's stem. Nothing else sets it, so a program added by watching gets "PathOfExileSteam".
  `inspection/version_info.cpp` already reads `ProductName`.
- **Steam.** `inspection/steam_library.cpp` reads `appmanifest_*.acf` for `appid` and `installdir`, but not `name`.
- **Navigation.** A card opens `Drawer` (`desktop/drawer.cpp`). The drawer shows status, last capture, settings and
  FPS rows, and has buttons for the report, game profile, artwork, locate and remove. Game-specific screens (Profile,
  Structure, How it works, Estimate, Sessions, Report, Trace, Findings, Retest, Compare) are separate pages in
  `MainWindow`'s stack. They use `MainWindow::game_`, which is the last game chosen. `Screen` and `Destination` are in
  `desktop/page.h`; routing is `MainWindow::go`.
- **Sessions.** `application::loadHistory(store, game, now)` (`application/sessions.cpp:108`) lists one game's
  recordings in run groups. No query lists recordings across games.
- **Anti-cheat.**
  - `src/inspection/rules/inspection_rules.json` has rules `ac.eac`, `ac.battleye`, `ac.gameguard`, `ac.xigncode`
    and `ac.vanguard` (weak), all matching files in the install folder.
  - `application::hasAntiCheatEvidence` (`capture_setup.cpp:17`) counts that evidence, and returns **false when the
    game was never inspected**. Its only use is to set `threadSkipReason`.
  - The overlay is not affected, and nothing is checked when the game starts.
  - `storage/profile_service.cpp:111` treats anti-cheat helper programs as "likely not the game" when a folder is
    added.
- **Hardware snapshot** (`domain/dto/hardware.h`):
  - CPU: brand, cores, caches, microarchitecture.
  - Memory: populated SMBIOS type 17 modules only, plus channel mode as Measured.
  - Storage: volumes with bus, media, link and physical drive number.
  - Displays: resolution, refresh, HDR and owning adapter LUID.
  - GPUs: PCI key, VRAM, PCIe current and maximum link, NVIDIA flag, capture selection.
  - Form factor from SMBIOS type 3.
  - Missing: baseboard, empty memory slots, integrated-GPU flag, display connection type and monitor name, GPU power
    limit and fan count.

  `hardware_snapshots` rows are immutable (an update trigger); adding a column is allowed. The SMBIOS raw table is
  already read (`inventory/memory_probe.cpp`, `hardware_service.cpp:120`).
- **Recorded sensors usable for the flow** (`capture/sensors/sensor_metrics.h`, `domain/metric_registry.cpp`):
  - Game process: CPU cores and percent of system, busiest thread in cores, working set, private bytes, page faults
    per second, I/O read and write rates, threads, handles.
  - System: CPU percent, per-core busy and performance, available memory, commit and commit limit.
  - The game's disk: read bytes per second, queue length, average read latency.
  - GPU: engine use by the game, per-process dedicated and shared GPU memory.
  - NVML: GPU utilization, memory utilization, VRAM used and total, temperature, graphics, memory and SM clocks,
    power, clock-event reasons, current PCIe generation and width, PCIe TX and RX rates.
  - Frames: drawn and shown.
- **Findings** (`analysis/rules/rules.cpp`):

  | Id | Finding |
  |---|---|
  | D01 | GPU limit |
  | D02 | CPU-side limit |
  | D03 | One thread near a full core |
  | D04 | System memory pressure |
  | D05 | Video memory headroom |
  | D06 | Storage stall |
  | D07 | Synchronization wait |
  | D08 | Shader compilation |
  | D09 | Private memory growth |
  | D10 | Thermal or power |
  | D11 | Frame cap or VSync |
  | D12 | Background interference |
  | D13 | Fewer frames shown than drawn |
  | D14 | Frame rate fell |
  | D15 | Other programs' code inside the game |
- **Combining recordings.**
  - Each recording's summary stores a frame-time histogram: 400 bins of 0.25 ms covering 0 to 100 ms, plus an
    overflow count and duration (`analysis/metrics/frame_metrics.h:24`, `frame_metrics.cpp:174`).
  - `analysis/compare/run_descriptor.h` has `loadGameRuns(db, game)` and `RunMetrics`.
  - `analysis/compare/fields.h` has `compareFields`, `differingFields` and `sameConfiguration` over the condition,
    hardware, build and collector fields.
  - Nothing combines recordings yet, except traits, which merge the recordings of one build.
- **Engines today.**
  - `inspection_rules.json` has `engine.unity.player`, `.data`, `.il2cpp`, `.mono`, `engine.unreal.engine_binaries`,
    `.paks`, `.shipping_exe`, `.prereq` and `.pipeline_cache`.
  - The signature scan (GAME_INSIGHT WP3) includes Unreal version banners.
  - `inspection/gamecode/` and REA name IL2CPP functions during deeper analysis.
  - `traits.cpp:443` maps thread names to roles with one generic substring table, the same for every engine.
- **PresentMon 2.6.1** (`docs/dev/presentmon-help-2.6.1.txt`) has beta options. Ludoris does not use them yet.
  - `--track_pc_latency`: app timing from games that emit PC Latency events, such as NVIDIA Reflex games.
  - `--track_hybrid_present`: marks cross-adapter copies.
  - `--track_app_timing` and `--track_frame_type`: need Intel-PresentMon provider instrumentation.

---

## 4. Work packages

Backend packages (WP1 to WP6) come first, each verified through the CLI and tests. The UI packages (WP7 to WP9) build
on them. Sizes are relative: S, M or L.

### WP1. Official title and launcher (M)

**Backend**
- New `src/inspection/launchers/launcher_catalog.{h,cpp}` and `launcher_rules.json`, which ships next to
  `inspection_rules.json`:
  - `identifyGame(exe, LauncherSources)` returns `LauncherMatch { launcher, title, appId, titleSource, evidence }`,
    or nothing.
  - `LauncherSources` carries the roots (ProgramData, the game folder) and a read-only `RegistryReader` interface.
    The real implementation is in `platform/`, using `RegOpenKeyExW` with `KEY_READ` and both registry views. A fake
    implementation is in `tests/`.
- Detectors, in order. The first one whose install location contains the program wins.
  1. **Steam:** `steamapps\common\<dir>`, then that library's `appmanifest_*.acf`. Extend `steam_library.cpp` to
     return `name`.
  2. **Epic:** `%ProgramData%\Epic\EpicGamesLauncher\Data\Manifests\*.item`, a JSON file with `DisplayName`,
     `InstallLocation` and `CatalogItemId`. At most 2000 files of 1 MiB each.
  3. **GOG:** `goggame-<id>.info` in the install folder (JSON `name`, `gameId`).
  4. **Xbox app:** the program is under a folder holding `MicrosoftGame.config` (XML with the display name). An
     `ms-resource:` name is not resolved; the next source is used instead.
  5. **Windows installed-programs list:** `HKLM` (64- and 32-bit views) and `HKCU`
     `...\CurrentVersion\Uninstall\*`. The entry used is the one whose `InstallLocation` contains the program; the
     longest such location wins, and empty or drive-root locations are ignored. The title is `DisplayName`.
     - The launcher comes from rules in `launcher_rules.json`, matched on the key name, `UninstallString` and
       `Publisher`.
     - Examples: `Steam App <n>`, `Battle.net`, the EA installer, `Uplay Install`/`upc.exe`,
       `Rockstar Games Launcher`, `RiotClientServices`, `Amazon Game Remover`, `GOG.com`.
     - When no rule matches, the launcher is "No launcher" (a standalone installer).
  6. **itch:** the path is under `itch\apps\`. The launcher is itch, and the title comes from the next sources.
- Title fallback when no list names the game:
  - the program's `ProductName`, unless it is generic (a list in `launcher_rules.json`: Unity, UnrealGame, Unreal
    Engine, Game, Launcher and similar);
  - then the install folder name;
  - then the program's stem.
- **Migration 0005** adds to `games`:
  - `title_source` (`player|launcher|uninstall|version|folder`, default `folder`);
  - `launcher` (an id, or NULL = not identified);
  - `launcher_app_id`;
  - `launcher_source` (`found|player|none`).

  - `artwork_source` (`player|launcher`, NULL when there is no artwork).

  Backfill for existing rows: `title_source = folder` when `display_name` equals the folder name or the program
  stem of `selected_path`, otherwise `player`. Existing artwork is `player`.
- `ProfileService`:
  - `add` and `relocate` run `identifyGame`, and replace `display_name` unless `title_source = player`;
  - `rename` sets `player`;
  - a new `setLauncher(game, id|none|auto)`.
- **Existing games:** after start-up, one background pass identifies games whose `launcher` is NULL and whose path
  is saved. It records `none` when nothing is found, so the pass is not repeated. It runs again on relocate and when
  a new build is inspected.
- **Cover art (Q2):**
  - **Source:** for a Steam game, the library cache under the Steam folder that holds the game's library.
    - Older Steam builds use `appcache\librarycache\<appid>_library_600x900.jpg`; newer ones use a per-app folder
      `appcache\librarycache\<appid>\` holding `library_600x900*.jpg`.
    - Accept either layout. When the portrait image is missing, use the largest JPEG or PNG in that folder that is
      at least 300 px wide.
  - **Copying:** the image goes through `ProfileService::setArtwork`, which already validates and enforces the 10 MiB
    limit, with a new `artwork_source = launcher`.
  - **The player's picture:** one the player chose (`artwork_source = player`) is never replaced. Removing it lets the
    launcher art come back.
  - **When:** the art is looked up with the launcher, during the backfill, and when the cached file changes.
  - **Other launchers:** only where they keep plain image files with a documented name. Start with Steam only, and
    add others when such a file is confirmed.
- `GameCard` gains `launcherText` and `titleSource`.
- **CLI:**
  - `games info` shows the title, title source, launcher, store id and the evidence;
  - new `games identify <id>` runs detection again and prints what matched;
  - new `games set-launcher <id> <launcher|none|auto>`.

**Rules:** read-only; files over their size cap are skipped; nothing is followed outside the named folders and keys;
only the title, launcher id and store id are stored.

**Tests**
- `tests/inspection/launchers_test.cpp` with synthetic temp trees: a Steam library, Epic manifests, GOG info, an Xbox
  config.
- A fake registry covering the Battle.net, EA, Ubisoft, Riot, Rockstar, Amazon, GOG and standalone cases.
- Also: generic `ProductName` rejected, longest match, malformed VDF, JSON or XML, size caps, a drive-root
  `InstallLocation`, and a player name never replaced.
- Cover art: both Steam cache layouts, a player picture kept, an image too large or broken, a missing cache folder.
- A migration test (4 → 5) with both backfill cases.

**Done when:** every fixture launcher is identified through the CLI. The live check is the user's: Path of Exile 2
should show "Path of Exile 2 · Steam", and Warcraft III should show "Battle.net".

### WP2. Anti-cheat check and careful mode (M)

**Known products.** New `src/inspection/protection/anti_cheat_rules.json`. For each product it lists:
- id and label;
- install-folder files and folders;
- service and driver names;
- process names;
- the names of programs that start the game for it (for example EAC's `start_protected_game.exe`, BattlEye's
  `<game>_BE.exe`).

The five current inspection rules stay as the install-folder source and gain the new products' files. Candidates are
EA AntiCheat, Tencent ACE, NetEase, HoYoverse's protector, Denuvo Anti-Cheat, PunkBuster, EQU8, nProtect, Ricochet,
FACEIT and ESEA (the last two are system-wide clients). **Add a name only when vendor documentation or wide public
documentation confirms it; never guess names.** Record the source of each name in the JSON.

**Sources, all read-only**
- *Game folder:* inspection evidence, as today.
- *This PC:* which anti-cheat services and drivers are installed and running. This uses
  `EnumServicesStatusExW(SC_MANAGER_ENUMERATE_SERVICE, SERVICE_WIN32|SERVICE_DRIVER, SERVICE_STATE_ALL)`, which works
  without admin rights. Only names are kept.
- *At launch:* when the target process is found, and before any sensor starts, one
  `CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS)` gives program names and parent ids without opening any process.
  - If the game's parent is a known starter program, that is observed evidence. It is stored for the game.
  - Known anti-cheat processes running at that moment are stored only as a fact of this recording, because a
    system-wide client may belong to another game.

**Never:** open, query or wait on an anti-cheat process or driver; read any module list; touch the game beyond what
it gets today.

**State per game**
- `found`: product names with their sources.
- `none_found`: inspected, no evidence, no association at launch.
- `unknown`: never inspected, or the inspection failed.

Careful mode applies when the state is `found` or `unknown`. Replace `hasAntiCheatEvidence` with
`protectionState(store, game)`, in which "unknown" means careful.

**Storage.** Migration 0005 table `game_protection(game_id, product_id, source CHECK IN ('install_folder',
'launch_parent'), first_seen_utc, last_seen_utc, PRIMARY KEY(game_id, product_id, source))`. The install-folder rows
mirror the evidence of the latest inspection. Processes running at launch go to `session_facts` as
`protection.running`.

**Policy.** `application/protection_policy.{h,cpp}` turns the state, the preferences and the per-game choice (Q3)
into a `ProtectionPlan`: open threads (yes or no), readout (yes or no), and reasons. Every Ludoris activity is listed
once, in code and in the user guide:

| Activity | What it touches | Careful mode |
|---|---|---|
| Frame timing (PresentMon) | Windows' system event stream, not the game | On |
| CPU, memory, disk and GPU counters | Windows counters and NVML; the game is opened only with "query limited information", as Task Manager does | On |
| Thread names and load | Opens each game thread with the lowest query right | **Off** (existing Q2 rule) |
| In-game readout | A see-through window over the game | **Off** unless turned on for this game after a warning (Q3) |
| Detailed recording | System kernel events (admin) | On, with a note |
| Game files, settings file, shader cache, deeper analysis | Files on disk | On |

**Where it applies**
- `captureRequest`.
- The point in `CaptureService` where the target is found. The launch check runs there, before the sensor sampler
  opens any thread. Add an ordering test.
- The overlay start.
- The Capture page, which shows "Careful mode: Easy Anti-Cheat found in the game folder. Off: thread details, in-game
  readout."
- The game page header and Settings tab (WP7).
- The report: "Thread details were off: anti-cheat (…)".

**CLI:** `games protection <id>` prints the state, products, sources and plan. `capture start` prints the plan.

**Tests**
- Fake service list and process snapshot interfaces.
- The policy table.
- "Unknown" leads to careful mode.
- A launch-parent match leads to `found`, stored.
- A system client running at launch leads to careful mode for that recording only.
- A capture-service test showing that no thread is opened when the launch check finds a product.
- The migration.

### WP3. Hardware facts for the drawing (M)

New facts in the snapshot:
- **SMBIOS:** type 2 baseboard manufacturer and product (never serial or asset tag). Type 17 records for every slot,
  empty ones included, giving the slot count and which slots are used. Extend `parseSmbiosRawFirmwareTable`.
- **Integrated graphics:** DXCore `DXCoreAdapterProperty::IsIntegrated` per adapter, matched by LUID; unknown when
  not available.
- **Displays:** from `QueryDisplayConfig`, the path target's `outputTechnology` (DisplayPort, HDMI, internal, …).
  From `DisplayConfigGetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME)`, the monitor's friendly name,
  sanitized and cut at 64 characters.
- **NVML:** enforced power limit and fan count, as Measured values with capability entries.
- **CPU power, probe only:** check whether Windows' "Energy Meter" or "Power Meter" counter sets expose processor
  power without admin on this PC. Record the result in `docs/validation/`. Add a sensor only if the probe finds one;
  otherwise CPU power stays "not measured".

**Storage.** `hardware_snapshots` gains `platform_json` (migration 0005, default `'{}'`), and new snapshots use
`schema_version 2`. Older snapshots read the new fields as `not_collected`, with the reason "recorded before Ludoris
read this".

**PC model.** New `application/pc_model.{h,cpp}`: `buildPcModel(snapshot, gameExe?)` builds a `PcModel` of
components and links.
- Each component has a kind, id, title, spec lines, status and source, and flags: used for recording, holds the game,
  integrated, empty slot.
- Each link has two ends, a kind (pcie, memory, sata, usb, display, power) and a label from the measured link (for
  example "PCIe 5.0 x16", "DisplayPort").
- Volumes are grouped into physical drives.
- The power supply is a component with status `unsupported` and the reason "Windows does not report the power
  supply".

**CLI:** `hardware diagram` prints the PcModel as JSON.

**Tests**
- Parser tests with synthetic SMBIOS blobs (baseboard, empty slots).
- PcModel tests for: one desktop GPU; a discrete plus integrated GPU; a laptop; two discrete GPUs; six drives; a
  display on the integrated GPU; missing values; an old snapshot.

### WP4. System flow of a recording (M)

New `application/flow.{h,cpp}`: `loadFlow(store, session, FlowWindow)`.
- **The window:** the whole recording, a time range, the slowest moments (one-second windows holding the 1 % slowest
  frames), or a finding's windows.
- The recording's own snapshot is turned into a PcModel, then each part gets its numbers (average, p95 and maximum,
  each with its source and note):

  | Part | Numbers |
  |---|---|
  | GPU | utilization, memory utilization, VRAM used of total, clocks, temperature, power against its limit, share of time with each clock-event reason |
  | CPU | the game's cores of the logical total, system percent, busy percent per core, busiest thread as a share of one core |
  | Memory | working set, private bytes, system available, commit, page faults |
  | The game's disk | read rate, queue length, latency |
  | PCIe | TX and RX, current generation and width against the maximum |
  | Display | frames drawn and shown per second, refresh rate, present mode |
  | Other programs | system CPU minus the game's CPU |

- **Marks come only from the recording's findings:**

  | Finding | Marked on |
  |---|---|
  | D01 | GPU |
  | D02 | CPU |
  | D03 | CPU ("one thread") |
  | D04 | Memory |
  | D05 | GPU memory |
  | D06 | The game's disk |
  | D07 | The CPU ↔ GPU link |
  | D08 | GPU and the disk holding the shader cache |
  | D09 | Memory |
  | D10 | GPU power or heat |
  | D11 | The GPU → display link |
  | D13 | Display |
  | D12, D15 | Other programs |
  | D14 | The timeline |

  Each mark carries the finding id, severity, confidence and its one-line text. "Sets the pace" is GPU (D01), CPU
  (D02), display cap (D11), or "not determined".
- **Narrative:** ordered steps disk → memory → CPU → PCIe → GPU → display. Each step has its numbers and notes, for
  example "process I/O, not the physical disk" and "device total, all programs".
- **Per-second series** for the timeline, taken from the stored one-second window features.
- Values that were not measured are null with a status, for example memory bandwidth and CPU power (unless WP3 found
  a counter).

**CLI:** `sessions flow <id> [--from S --to S | --slowest | --finding Dnn]`.

**Tests:** synthetic recordings using the existing analysis test helpers:
- GPU-bound → GPU sets the pace;
- CPU-bound;
- a storage stall marks the game's disk;
- no NVML → GPU values null with a status;
- an old snapshot;
- a time window narrows the numbers.

### WP5. Game analysis across all recordings (L)

**Goal.** The game page's verdict and overall results come from every recording of the game. Each recording keeps
its own report, unchanged.

**Inputs.** Every completed local recording of the game (`loadGameRuns`), each with:
- its `RunDescriptor` (conditions, hardware, build, collector);
- its summaries, including the frame-time histograms;
- its findings, one-second window features, session facts and traits.

Imported recordings, which come from other PCs, are listed as "Other PCs". They are never mixed into this PC's
numbers or drawing.

**Setups**
- Group recordings with the existing field comparison (`compareFields`, `sameConfiguration`): same build, same
  hardware fields, same stated or detected settings (resolution, preset, upscaler, frame cap), same kind of recording
  (baseline or detailed).
- Recordings whose settings are unknown join a setup only when everything known agrees, and the setup is labelled
  "settings not stated".
- The current setup is the setup of the newest included recording. The headline numbers describe it. Each other
  setup is listed with its recordings, total time, and differences from the current one.
- **Included recordings:**
  - every completed baseline recording, except those under 2 minutes, which are listed as left out;
  - a recording the player leaves out ("Leave out of game analysis", a per-recording flag stored with the session in
    migration 0005) is excluded until put back.

**Numbers for a setup**
- Average FPS is total frames ÷ total active time.
- Percentiles and 1% low come from the summed histograms. The method note states the 0.25 ms bin width and how
  frames over 100 ms are counted.
- Frames shown come from the same calculation on the `displayed` domain.
- Stutters per hour.
- Spread: lowest and highest recording average and 1% low, with the count.
- Trend: one point per recording over time, with markers where the build, driver, hardware or settings changed.

**Findings across recordings, per rule.** For each rule: triggered in N of M recordings, the share of time, the
highest confidence, and the most common classification. The game-level status follows a fixed table in
`analysis/game/game_rules_config.h`, versioned starting at 1.0.0:

| Status | When |
|---|---|
| Recurring | triggered in at least 2 recordings and in at least half of the setup's recordings or time |
| Occasional | triggered, but below Recurring |
| Seen once | triggered in one recording out of two or more |
| Gone after a change | triggered in every recording before a setup change and in none of at least two after it; shown under "What changed" |
| Not seen | evaluated in every recording, never triggered |
| Cannot be checked | unavailable in every recording |

The game-level confidence is the most common confidence among the recordings where the rule triggered. It is never
higher than the best single recording's.

**Strengths and weaknesses.** New `analysis/game/strengths.{h,cpp}`, with thresholds in the config and a rules
version.
- **Weaknesses:** Recurring findings, ordered by severity and share of time. Each says "in N of M recordings" and
  links to the recording that shows it most clearly.
- **Strengths:** measured qualities that meet a threshold across the setup. Each states its numbers and count.
  Starting catalogue:
  - even pacing: 1% low ≥ 75 % of the average;
  - rare stutters: under 1 per 10 minutes, over at least 30 minutes;
  - every frame reaches the screen: shown ≥ 98 % of drawn;
  - processor headroom: busiest thread under 70 % of a core at p95, and the game using under half of the logical
    processors. This one needs thread data; otherwise no claim is made.
  - video memory headroom: peak at most 80 % of the total;
  - system memory headroom: available memory never under 20 %;
  - steady memory: no D09 in any recording of 30 minutes or more;
  - no storage stalls: D06 evaluated in every recording and never triggered;
  - no heat or power slowdown: no thermal clock-event reason in any window, and no D10;
  - the frame rate holds over long play: no D14 in recordings of 30 minutes or more.
- A strength needs at least two recordings, or 30 minutes in total. Below that, the page says "Too little recorded
  to name strengths yet".
- A strength is suppressed when a related finding is Recurring.
- Every item lists its sources: recordings, metrics and rule ids.
- Engine facts from WP6 may appear, with their own confidence, for example "Unreal: the game thread was the busiest
  thread in 5 of 7 recordings".

**Verdict.** A deterministic template in plain words:
1. The basis: "Across 7 recordings (9 h 20 min) on this PC, with the current build and settings".
2. What set the pace, and how often: "the graphics card in 6 of 7".
3. The headline numbers.
4. The top weakness, then the top strength.
5. The biggest open question, and the guided experiment that would answer it (GAME_INSIGHT "Find out").

Wording follows the confidence categories.

**What changed.** The current setup against the previous one: changes in average, 1% low and stutters, which fields
differ (build, driver, settings), and findings that are "Gone after a change" or new.

**Flow across recordings.** `loadGameFlow(store, game, setup)` feeds WP9's "All recordings" view.
- It pools the one-second window features of every included recording in the setup: time-weighted averages, with
  p95 and maximum over all pooled windows.
- It uses the setup's hardware snapshot (one hardware configuration by definition).
- Marks come from Recurring and Occasional findings, with "N of M" badges. "Sets the pace" is the most frequent one.

**Cost.**
- Computed on the worker thread and kept in memory, keyed by the game, the included recordings and their analysis
  versions.
- Recordings whose summaries are out of date are re-analysed first (`ensureAnalyzed`, as `loadHistory` does), with
  progress shown.
- Target: under 300 ms for 50 recordings, without the flow. The flow pools windows only when it is shown.

**CLI:**
- `games analysis <id> [--setup current|all|<n>] [--json]` prints the verdict, numbers, findings table, strengths,
  weaknesses and setups.
- `games flow <id> [--setup …]`.
- `sessions include <id> yes|no`.

**Tests**
- Synthetic multi-recording games:
  - the time-weighted average differs from the mean of averages, and the test asserts the right one;
  - pooled histograms match pooling the raw frames within the bin width;
  - setups split on a build, driver, settings or hardware change;
  - Recurring, Occasional, Seen once and Gone after a change;
  - strength thresholds and suppression.
- Edge cases: a single recording, short recordings left out, a recording left out by the player, imported
  recordings kept apart, detailed recordings in their own setup, a recording deleted.

### WP6. Unity and Unreal: the most Ludoris can learn from outside (L)

**Principle.** Everything here comes from:
- files on disk: the install folder and the game's own user folders;
- Windows' and PresentMon's system event streams;
- the existing outside measurements.

Nothing attaches to the game or talks to it. That rules out Unity's player connection and profiler, Unreal Insights,
console commands, and launch arguments such as `-log` or `-trace`. Nothing reads the game's memory or module list.

Careful mode (WP2) applies as usual: file reads and system streams stay on. Items that need thread names say "Not
available: anti-cheat" and use the fallback named for them.

**Rule files.** New versioned `src/inspection/rules/engine_rules.json`. Every name in it cites its public source:
- engine docs or public source for Unreal module and thread names;
- Unity docs, or the locally built Unity fixtures (read only, never started), for Unity names.

**Never guess names.** Only recognized names and values are stored, cut at 64 characters, never surrounding text or
file lists.

#### A. From the files (every inspection, game closed or not)

**Unity**
- **Version:** from `UnityPlayer.dll` (already read), confirmed by the version string in the header of
  `<Game>_Data\globalgamemanagers` or `data.unity3d`. Read only the first 64 KiB.
- **Scripting:**
  - IL2CPP: `GameAssembly.dll` plus `il2cpp_data\Metadata\global-metadata.dat`. The metadata header gives the
    version; an unexpected header means "metadata encrypted or obfuscated".
  - Mono: `Managed\*.dll`.
- **Settings in `<Game>_Data\boot.config`** (plain text), recognized keys only: graphics jobs (and native graphics
  jobs), incremental garbage collection time slice, scripting runtime, HDR display, single instance, VR, and the
  player-connection keys, which indicate a development build. Confirm the key list against a fixture build.
- **Company and product:** from `<Game>_Data\app.info` (two plain lines). They locate the game's user folder and
  settings key (Q5, Q6).
- **Render pipeline and packages:** exact-match recognized assembly names, either as `Managed\` file names (Mono) or
  as strings in `global-metadata.dat` (IL2CPP, scanned like the signature scan).
  - Pipelines: Universal or High Definition (otherwise Built-in).
  - Entities, Burst (`lib_burst_generated.dll`), Addressables (`StreamingAssets\aa\`), Input System, Cinemachine,
    Netcode / Mirror / Photon / FishNet, FMOD and Wwise for Unity, Timeline, VFX Graph, Steamworks.NET, upscaler
    plugins.
- **Content packing:** count and total size of `sharedassets*`, `resources.assets`, asset bundles and
  `StreamingAssets`, as context for loading.

**Unreal**
- **Engine version:** the exact `++UE<n>+Release-<n.n>` banner from the signature scan, stored as a value, plus the
  version resource.
- **Build type:** Shipping, Test or Development, from the program's name. Non-shipping builds log more (Q5).
- **Project name:** from `<Project>\Binaries\Win64\`. It locates `%LOCALAPPDATA%\<Project>\Saved\`.
- **Containers (`Content\Paks\*.pak`, `*.utoc`, `*.ucas`):** read only the fixed pak footer and `.utoc` header:
  - container format version;
  - index encrypted, yes or no;
  - encryption key present, yes or no (never the key or its id);
  - compression methods (Oodle, Zlib, LZ4);
  - IoStore flags (compressed, encrypted, signed, indexed);
  - entry counts and sizes.

  For an unencrypted pak index, store counts by kind only (maps, shader libraries, audio banks, movies), never names.
  An encrypted index is never read.
- **Shader and PSO caches shipped:** pipeline caches (the existing rule) and shader libraries (counts from readable
  indexes). These change how D08 and shader warm-up are worded.
- **Modules compiled in:** the program's readable data holds `/Script/<Module>` names for every reflected module.
  A signature-scan family matches only names on the recognized list, for example:
  - Niagara, Chaos, Landscape, Foliage, Water, PCG, MassEntity, StateTree, GameplayAbilities, EnhancedInput,
    CommonUI;
  - MetaSound, Wwise and FMOD integrations, Bink and media;
  - Steam and EOS online subsystems;
  - upscaler and Reflex plugins.

  Verify every name against public Unreal sources. If the program's sections are encrypted (existing entropy check),
  this is reported as not readable.
- **Player overrides:** in `%LOCALAPPDATA%\<Project>\Saved\Config\Windows\`, alongside `GameUserSettings.ini`
  (D-11), also read `Engine.ini` and `Scalability.ini`. Recognized keys only:
  - scalability groups (`sg.*`), screen percentage, dynamic resolution and resolution quality;
  - global illumination and reflection method, Nanite, ray tracing, virtual shadows;
  - `t.MaxFPS`, VSync, `FrameRateLimit`;
  - streaming pool size, shader pipeline cache settings, upscaler keys.

  Extend `settings_parse.cpp` and `conditions_fill.cpp`.

#### B. From recordings (every recording)

**Engine thread roles** (needs thread names, so off in careful mode). New `engine_threads.json`, versioned, by
engine and version range. It replaces the generic table in `traits.cpp:443` for known engines and keeps it as the
fallback.
- *Unreal:* GameThread; RenderThread; RHIThread; task-graph and foreground or background workers; audio; I/O
  dispatcher; async loading; pool threads.
- *Unity:* the main thread (the first thread created); the graphics device worker (render); job workers and
  background job workers; async read and preload loading threads.
- **Estimates:**
  - In seconds that contain slow frames, which role's thread was busiest, and how often. "The game thread was the
    busiest thread in 82 % of slow seconds" separates game-thread-bound from render-thread-bound play. GPU-bound play
    comes from D01.
  - Worker use: how many workers did real work.
  - Confidence: "Possible", or "Likely" when supported by D02 or D03. Raise it only after the user's live test
    confirms the names.
- **Careful-mode fallback:** CPU-limit estimates without roles (D02, busiest-core share) and PC Latency timing, when
  present.

**Stutter patterns** (no thread names needed; analysis only):
- **Periodic stutters:** regular spacing of stutter times. A period near Unreal's default garbage-collection
  interval, or Unity stutters that line up with drops in private memory after growth, read "Possible: matches
  garbage collection". The thresholds are tested on synthetic series.
- **Streaming stutters:** stutters during read bursts on the game's disk (D06), plus I/O and loading-thread activity
  when thread data exists.
- **Shader warm-up across recordings** (uses WP5): on the same build and driver, compare the stutter rate of the
  first recording with later ones, together with the driver shader-cache growth per recording.
  - A large drop, with cache growth only at first, reads "Shaders were compiled during the first play and then
    cached" (Likely).
  - A new rise after a driver update is explained as expected.
  - Unreal games that ship a pipeline cache are worded accordingly.

**PresentMon beta options** (system event stream; allowed in careful mode):
- `--track_pc_latency`: games that emit PC Latency events (NVIDIA Reflex titles, including many Unreal games) give
  per-frame app timing, which splits a frame into game simulation, render submission and GPU, plus PC latency. This
  is the most direct engine timing available without touching the game.
  - Map the new columns in `field_map.h` and store them per frame (new nullable `frame_intervals` columns,
    migration 0005).
  - Show them in the report and the trace.
  - Rules use them only after validation.
- `--track_hybrid_present`: marks frames copied across adapters, for example a display on the integrated GPU while
  the discrete GPU renders. Shown on the flow's display link (this PC has two adapters).
- `--track_app_timing` and `--track_frame_type`: only if cheap. Otherwise "not reported".
- **Validation:** check each option with the test renderer and `fake-node` CSV fixtures, and measure overhead with
  `overhead.ps1`. Each is a preference, on by default only if its overhead is negligible.

**Engine logs (Q5)**
- **When:** once, after the game has closed, and only when the log's modified time falls inside the recording's run.
  Read the last 4 MiB at most.
- **Where:**
  - Unity: `%USERPROFILE%\AppData\LocalLow\<Company>\<Product>\Player.log`.
  - Unreal: `%LOCALAPPDATA%\<Project>\Saved\Logs\<Project>.log`. Shipping builds often write none, which reads
    "not written by this game".
- **What is kept:** `engine_log_rules.json` lists recognized patterns, and only these values are stored:
  - engine version;
  - graphics API, feature level and shader model;
  - GPU name in use;
  - VRAM reported;
  - job worker count;
  - Unity's memory set-up summary numbers;
  - counts of shader or pipeline compile messages and asset load errors;
  - a crash marker.

  Never free text, paths, user names, network addresses or account names.

**Unity settings key (Q6):** `HKCU\Software\<Company>\<Product>`, read-only.
- Recognized keys only: screen width, height and fullscreen mode, quality level, and game keys that match the
  settings vocabulary.
- Strip the `_h<number>` suffix Unity adds to names.
- The values fill conditions like D-11 settings.

#### C. Where it shows
- "How it works" gains an engine section (Unity or Unreal) grouping these facts by area, each with confidence and
  sources.
- WP5's verdict, strengths and weaknesses can cite engine facts.
- The report shows PC Latency timing when present.
- Careful-mode gaps say what was not available and why.

**Tests**
- **Unity, synthetic:** data folders with `boot.config`, `app.info`, metadata headers (good and unexpected), managed
  assembly names, and metadata containing recognized names.
- **Unity fixtures:** the locally built fixtures (`tools\build-unity-fixture.ps1`, read only, never started) in the
  `gamecode` suite.
- **Unreal, synthetic:** pak footers and `.utoc` headers built by test helpers from the public format, encrypted and
  not; PE fixtures with `/Script/` strings and a version banner; `Engine.ini` and `Scalability.ini`.
- **Analysis:** thread-role tables over fake thread samples; careful-mode fallbacks; periodicity on synthetic stutter
  series; shader warm-up across synthetic recordings; PresentMon beta columns from CSV fixtures.
- **Logs:** synthetic logs whose personal-looking lines must be dropped. Registry values through the fake reader.
- **Live check, the user's:** Unity and Unreal games from their own library. Ludoris names the engine version, the
  pipeline or modules, and the thread roles (outside careful mode), and plausible PC Latency timing for a Reflex game.

### WP7. Game page and recent sessions (L)

**Card and list.** The card shows: title (official) / launcher line (secondary, neutral icon) / "when · length" /
rule / metrics. `kCardHeight` goes from 460 to 484, and the cover keeps its height. In the list view, the game column
subline becomes "Steam · 4K · High".

The card's Avg FPS and 1% low are the game analysis numbers for the current setup. Fill them in `loadLibrary` from a
light version of WP5 (histograms and frame totals only).

```
┌──────────────────────────┐
│          cover           │
├──────────────────────────┤
│ Path of Exile 2        › │
│ ▣ Steam                  │
│ Yesterday · 30 min       │
│ ──────────────────────── │
│ Avg FPS     │ 1% low     │
│ (avg)       │ (1% low)   │
└──────────────────────────┘
```

**Game page.** New `desktop/game_page.{h,cpp}` replaces `Drawer`, and `drawer.*` is removed. A card's click or Enter
opens it.

```
← My games
┌──────┐  Path of Exile 2                               [ Record ] [ Before you play ] [ ⋯ ]
│cover │  ▣ Steam  ·  ● Report ready  ·  ◆ No anti-cheat found
└──────┘
 Overview   Sessions   Estimates   How it works   Files and code   Settings
───────────────────────────────────────────────────────────────────────────────────────────
 (tab content)
```

- **Header chips:** status, and anti-cheat: "No anti-cheat found" (neutral), "Easy Anti-Cheat · careful mode"
  (amber), or "Anti-cheat not checked yet · careful mode" (amber).
- **The ⋯ menu:** Locate program…, Choose artwork…, Rename…, Change launcher…, Remove from library….
- **Tabs:**

  | Tab | What it holds |
  |---|---|
  | Overview | **The game analysis (WP5), built from all recordings.** See the layout below. |
  | Sessions | This game's history (today's HistoryPage). Each row shows whether the recording is in the game analysis, with a toggle. Opening a recording shows Report inside the tab, with Trace, Findings and Retest from there. An in-tab trail ("Sessions › <date and time> › Trace") and Back. The report labels its numbers "This recording". |
  | Estimates | Before you play (EstimatePage) and Compare builds (ComparePage), side by side behind a two-way switch |
  | How it works | HowItWorksPage |
  | Files and code | File inspection (ProfilePage), Structure and evidence, Deeper analysis |
  | Settings | **Profile:** name and its source ("from Steam"), launcher and its source, program path, remember path, artwork. **The game's settings:** the settings-file, Windows and driver section, moved out of ProfilePage. **Anti-cheat and monitoring:** the WP2 plan and its reasons, plus the readout choice for this game (Q3) |

**Overview layout** (the game analysis, top to bottom):

```
 Current setup · 7 recordings · 9 h 20 min ▾          (setup picker: current, each other setup, other PCs)
┌ Verdict ─────────────────────────────────────────────────────────────────────────────────────┐
│ Across 7 recordings on this PC … the graphics card sets the pace in 6 of 7 (Likely) …        │
└──────────────────────────────────────────────────────────────────────────────────────────────┘
 Avg FPS   1% low   Shown   Stutters/h   Spread            Trend (one point per recording, change markers)
┌ Strengths ───────────────────┐ ┌ Weaknesses ──────────────────┐
│ ✓ Even pacing … 6 of 7       │ │ ▲ Waits between frames … 5/7 │
└──────────────────────────────┘ └──────────────────────────────┘
 System flow: All recordings ▾  [3D flow, WP9]          Findings across recordings (status, N of M, link)
 Engine (Unity/Unreal facts, WP6) · What changed · Recent recordings → All sessions
```

- With no recordings, the Overview shows inspection facts, the estimate, and "Record a session to see how this game
  runs".
- With one recording, it says "Based on one recording" and shows no strengths.

**Embedding the existing pages**
- `Page` and the QWidget pages get an embedded mode. It hides their own title and subtitle row, because the header
  shows the game; their action rows and loading stay.
- `Destination` gains an optional `GameTab`.
- `MainWindow::go` routes Profile, Estimate, Sessions-with-a-game, Report, Trace, Findings, Retest and Compare to
  `GamePage::show(tab, view, ids)`. Pages keep emitting `navigate` unchanged.

**Navigation.** The side menu becomes: My games, Sessions, My hardware, Capture, Preferences. "Game profile" and
"Compare" go. The breadcrumb reads "My games / Path of Exile 2 / Sessions / Report".

**Sessions (recent, all games)**
- New `application::loadRecentSessions(store, RecentRequest{limit, offset, game, kind, search})`. Each row has:
  session and game ids, title, launcher, artwork, when, length, kind, state and completeness, avg, 1% low, shown,
  and the top finding.
- Rows come newest first, 50 at a time, with "Show more".
- Filters: a game picker, Baseline or Detailed, and a title search.
- Rows without summaries are analysed on the worker thread, only for the rows shown.
- Reports kept from a removed game appear under "Removed game".
- Clicking a row, or pressing Enter, opens Game page › Sessions › Report.
- A row's menu has Export… and Delete…, reusing HistoryPage's actions.

**After a recording is saved,** and on the tray's review, Ludoris opens Game page › Sessions › Report.

**Keyboard and focus**
- Escape or Back returns to My games with focus on the same card.
- Ctrl+Tab and Ctrl+Shift+Tab switch tabs; arrow keys move along the tab row.
- Every control has an accessible name.

**Dev tools.** The screenshot harness adds the game page (every tab), recent sessions, and the card with a launcher,
and drops the drawer shot. Update `ui-lifecycle` wherever it used the drawer.

**Tests:** `loadRecentSessions` covering order, paging, filters, a removed game, imported recordings and failed
recordings. Desktop build, screenshot harness, and the three lifecycle modes.

### WP8. 3D PC model on My hardware (L)

**Dependencies.** Add `qtshadertools` to the `desktop` feature in `vcpkg.json`, for the `qsb` host tool only. Record
it in `docs/dev/ENVIRONMENT.md`, with the licence note from §2. No new Qt runtime DLL may enter the ZIP: compare the
package file list before and after.

**Scene layout.** New `desktop/pc3d/pc_scene.{h,cpp}`: pure C++ with no GPU, testable in `tests/`. It turns a
PcModel into a deterministic scene: primitives (box, rounded box, cylinder, cable tube along a path, plane), each
with a transform, material, part id and label anchor. Units are millimetres, close to real sizes.
- **Board:** an ATX-like plate, or a laptop chassis when the form factor is laptop.
- **Processor:** a socket with a heat spreader block at the upper left.
- **Memory:** a slot row to its right, with used and empty slots (count from WP3).
- **Graphics card:** the main card in the first x16 slot, as a long card with a shroud. Fans are drawn only when the
  fan count is known; otherwise the shroud is plain.
- **Drives:** M.2 sticks on the board, SATA and USB drives as boxes beside it.
- **Displays:** standing monitors in front of or beside the PC, each cabled to the port of the adapter that drives
  it, labelled DisplayPort or HDMI.
- **Integrated GPU:** a marked area on the processor, with its own cable when it drives a display.
- **Caps:** four drives and four displays, then a label "and N more".
- **Power supply:** not drawn on My hardware, because it is not detectable. In the flow's power view (WP9) it is a
  ghosted box labelled "not detectable".

**Renderer.** New `desktop/pc3d/pc_view.{h,cpp}`, a `PcView : QRhiWidget` with the Direct3D 11 backend.
- **Shaders:** a lit material shader (hemisphere ambient, one key light, one rim light, plus an emissive term for
  accents), and a cheap contact-shadow quad under each part. Selection and hover are shown by colour and emissive
  uniforms, with an edge line pass for the outline. The shaders are GLSL 440 sources in `src/desktop/pc3d/shaders/`,
  compiled to `.qsb` by `qsb` at build time and embedded as Qt resources.
- **Look:** dark matte materials from the app palette (board `#15191C`, parts `#191D20` to `#2A3136`, edges
  `#303539`), and a background that fades into the page colour `#101316`.
  - Lime emissive marks the GPU used for recording and focus.
  - Amber marks warnings, for example a degraded link "x8 of x16" or a missing value.
  - Blue is reserved for estimates.
  - 4× MSAA.
- **Camera:** orbit within limits, starting at a three-quarter view.
  - Mouse: drag rotates, the wheel zooms, a double-click resets.
  - Keyboard: arrows rotate, + and − zoom, Home resets.
  - Tab and Shift+Tab step through parts, and the camera eases to the chosen part.
- **Picking:** a ray from the cursor is tested against the parts' boxes on the CPU, with no GPU read-back.
- **Labels and tooltips:** a transparent child widget painted with QPainter at projected anchor points. Segoe UI
  semibold titles and monospace spec notes. Labels hide when they would overlap.
- **Interaction:**
  - On hover a part lifts 3 mm and gets a lime outline and a tooltip (title plus three spec lines).
  - Clicking or pressing Enter selects the part, and the panel on the right shows today's card for it (reuse
    `makeCard`).
  - A "3D | List" switch, remembered in `ui.hardware_view`. List is today's card grid and the full text equivalent.
- **Rendering cost:**
  - Frames are drawn only when something changes. Idle means no frames.
  - GPU resources are released when the widget is hidden (`releaseResources`).
  - While a recording runs and Ludoris's window is not in front, nothing is drawn.
  - Target: one frame under 4 ms of GPU time on this PC's integrated GPU at 1360 × 790 and 150 %.
- **Fallback:** if QRhi cannot start (no Direct3D 11 device, remote session, basic display driver), the page shows
  List with the note "The 3D view needs Direct3D 11", and records why in the log. Never retry in a loop.
- **Accessibility:** a `QAccessibleInterface` exposes the parts as children with names and descriptions, in the same
  order as Tab.

**Tests**
- Scene tests, with no GPU: every part placed, no overlapping boxes, the same output for the same model, the caps,
  the laptop variant, an old snapshot.
- Picking tests: a ray hits the expected part from three camera angles.
- Screenshot harness: `grabFramebuffer()` of synthetic models (desktop, discrete plus integrated GPU, laptop, two
  GPUs, many drives, missing data) at 100 % and 150 %, plus the forced-fallback path.
- Review the shots by eye before committing; the bar is "well drawn and matching the app".

### WP9. System flow on the game page (L)

New `desktop/flow_view.{h,cpp}`: the 3D PC model (WP8's `PcView`) in flow mode, a narrative column, and a timeline.

**Two modes**
- **All recordings** (the default on the game page Overview): WP5's `loadGameFlow` for the chosen setup. Numbers are
  pooled across the setup's recordings, and marks carry "N of M" badges. The timeline is replaced by the per-recording
  trend: clicking a point switches to that recording.
- **One recording:** WP4's `loadFlow`. This is "System flow" in any recording's report, and opens from a finding with
  that finding's moments.

**How it shows things**
- **Data paths** are tubes along the board traces and cables (disk → processor, processor ↔ memory, processor → GPU
  over PCIe, GPU → display). Bright pulses move through them, done with a scrolling texture coordinate in the shader.
  Pulse speed follows the throughput on a log scale, tube brightness follows the throughput class, and labels give
  the measured numbers.
- **Load:** each part shows how busy it was as an emissive fill level or a ring at its base. The processor's top
  shows one small tile per logical core, drawn as instanced quads and coloured by busy percent.
- **Marks:** a "Sets the pace" badge, and amber marks from findings, both as 2D badges in the label layer. Clicking a
  mark opens the finding.
- **Not measured:** dotted grey tubes labelled "not measured" (memory bandwidth, CPU power).
- **Camera:** the camera eases to the part a finding is about when that finding is chosen.

**Power view toggle:** GPU board power (average and maximum against the limit, plus clock-event reasons), CPU power
only when measured, and a ghosted "Power supply · not detectable".

**Timeline:** a frame-time strip (reuse `charts.cpp`) with a draggable window. Choices: Whole recording, Slowest
moments, Custom. A Play button steps through the one-second windows at 4×.

**Motion**
- Animation runs only while the view is visible and the window is active.
- It stops when the window is hidden or minimized.
- It honours Windows' "Show animations" setting (`SPI_GETCLIENTAREAANIMATION`) by showing static arrows when that is
  off.
- It runs at most 30 fps and uses under 1 % of one core; check this like `ui-lifecycle` does.

**Tooltips:** every number shows its source and note.

**Tests:**
- Screenshot harness on synthetic recordings: GPU-bound, CPU-bound, storage stall, no NVML.
- The animation's CPU cost check.
- The lifecycle modes pass.

### WP10. Checks, documents and hand-over (S)

- **Test runs:** release `all`, ASan `all`, `e2e`, `ui-lifecycle` in all three modes, `package`, `smoke`,
  `check-placeholders`, `check-publish`.
- **Documents:**
  - user guide: game page, the game analysis and how recordings are combined (setups, left-out recordings),
    sessions, launchers, careful mode with the activity table, Unity and Unreal facts, drawing and flow;
  - `LIMITATIONS` (§6);
  - `MASTER_PLAN` §3.3 (D-13, D-14, D-15, D-16, the D-7 amendment and the D-11 extension);
  - `docs/validation/game-page.md` with the commands and results;
  - `IMPLEMENTATION_STATUS.md`.
- **Hand-over:** back up the user's data, install the build, and give the user a live checklist:
  - their two games' titles and launchers;
  - careful mode on an anti-cheat game, if they have one;
  - the drawing matching their PC;
  - a recording's flow, and the game analysis after several recordings of one game;
  - a Unity game and an Unreal game from their library: engine facts, thread roles (if no anti-cheat), and PC
    Latency timing for a Reflex game.

---

## 5. Order, commits and checks

Run the backend first, each package verified through the CLI and tests: WP1, WP2, WP3, WP4, WP5, WP6. Then the
interface: WP7, WP8, WP9, and finally WP10. One commit and push per WP after its tests and both checks pass.

The only experiments are WP3's CPU power probe and WP6's PresentMon beta options. The PresentMon options are tried
with the test renderer first. Neither needs admin.

---

## 6. What stays unknown, and how it is shown

| Not knowable from Windows without a driver or admin | Shown as |
|---|---|
| Power supply model and wattage, case, cooling, fan curves | Left out; the power view shows a ghosted "not detectable" supply |
| CPU power (unless the WP3 probe finds a counter) | "Not measured" |
| Memory bandwidth, and channel mode when firmware does not say | "Not measured" or "unknown" |
| Whether a drive uses processor or chipset lanes, and lane sharing | Drives connect to the board without that claim |
| Per-process PCIe traffic and GPU power | Device totals, labelled "all programs" |
| Launcher for a game that none of the lists name | "Launcher not identified", and the player can set it |
| Anti-cheat whose files and services are not in the list | Careful mode only if it is found or the game is unchecked. The product list is versioned and grows. |
| Engine settings and content inside encrypted paks | "Packed and encrypted: not readable"; only headers are used |
| Per-frame split of game logic, rendering and GPU, for games that emit no PC Latency events | Per-second estimates from thread roles, labelled as estimates |
| Engine thread roles in careful mode | "Not available: anti-cheat", with the estimate that does not need threads |
| Which part of the game (menu, city, combat) a recording covers | Setups cannot tell; the player can leave a recording out of the game analysis |

---

## 7. Risks

- **Launcher formats change.** Each detector fails closed to the next one. Size and count caps apply. Tests use
  malformed files.
- **The installed-programs list matches the wrong entry.** The program must be inside `InstallLocation`, the longest
  match wins, and drive roots are ignored.
- **Careful mode hides thread detail on anti-cheat games.** This is accepted (user decision Q2 of 2026-12-28); the
  screen says what is off and why.
- **The restructure breaks flows.** The screenshot harness covers every tab, and the three lifecycle modes and the
  e2e run must stay green.
- **The drawing gets busy on large PCs.** Layout caps and "and N more" handle it; List is always available.
- **3D fails on some PCs** (remote desktop, a basic display driver, an old GPU). This is detected once, the page falls
  back to List, and the log says why.
- **Writing a renderer is the largest new code in this plan.** Keep it small: a handful of primitives, one lit shader,
  one edge pass, CPU picking, on-demand frames, and no general scene graph.
- **Combined numbers hide differences between scenes.** Recordings of a menu and of a busy fight share a setup. The
  game analysis shows the spread and each recording as its own point, lists short recordings as left out, and lets
  the player leave any recording out.
- **Engine thread names change between engine versions,** and cannot be checked here: the Unity fixtures are never
  started, and there is no Unreal fixture. The role tables are versioned and cite their sources. Role-based estimates
  stay "Possible" until the user's live test confirms them.
- **PresentMon beta options may cost more or report nothing.** Measure overhead first. They stay off unless they
  are cheap, and each is a preference.
- **Shader tooling licence.** `qsb` is GPLv3 and is used only at build time. If a review finds that a problem, switch
  to runtime baking with the LGPL Qt Shader Tools library and accept one more DLL in the ZIP.

---

## 8. Observed while planning (not part of this plan)

The public repo has no licence file, so by default nobody else may reuse its code. Choosing a licence is the user's
decision. It must stay compatible with Qt's LGPL, with Ghidra and Temurin (shipped as separate programs), and with
the NVAPI headers, which are MIT.
