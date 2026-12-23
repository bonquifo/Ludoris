# Plan: read a game's code structure, and explain it in plain words

Prepared 2026-12-23 in a planning session (Opus 5.6) for an implementing session (Sonnet). Nothing in this plan is
implemented yet. Progress goes in `IMPLEMENTATION_STATUS.md`, not here.

**Goal.** Ludoris should show how a game is built to handle memory, loading, threads and its per-frame work, using
[REA](https://github.com/morluto/rea) to read the game's files, and explain the results in plain words that Ludoris
writes itself. The existing "Deeper analysis" feature must also become usable from the app.

**Authority.** The user's decisions in §2, then `CLAUDE.md`, the spec, `MASTER_PLAN.md`, then this plan. All standing
rules still apply: at most two subagents, no elevation, never launch, inspect or capture a real game, no personal paths
in the repo, `check-placeholders` and `check-publish` before every push, one commit and push per work package.

---

## 1. What the player gets

| Game type | Today | After this plan |
|---|---|---|
| Unity, Mono scripts | Imports of a small launcher program | Named classes and functions, the calls between them, what per-frame code can reach |
| Unity, IL2CPP scripts | Same | The same, with addresses. Fewer calls are visible because the compiler merges and inlines code |
| .NET games (XNA, MonoGame, FNA) | Little | Same as Unity Mono |
| Unreal, custom engines, other native games | Imports; Ghidra if it is set up | **No new detail from REA.** Ghidra becomes easy to set up and its results readable |
| Encrypted or protected code | Refused | Refused, with the reason shown |

Say this limit openly in the user guide. REA names a game's own functions only where the game ships those names, which
means Unity and .NET. Many large games use Unreal or their own engine and gain only the Ghidra fixes.

What stays true: files show what code *can* do, not what runs or what costs time. No result here may change a
performance finding, a comparison or an estimate.

---

## 2. Decisions

### Settled by the user (2026-12-23)
1. Include REA for game structure analysis, **inside the main Ludoris download**.
2. **No AI model.** The user does not want one running on players' hardware just to summarize. Ludoris writes the
   explanations from fixed text. (An earlier version of this plan used Ollama; that is withdrawn.)
3. Fix the three "Deeper analysis" problems.
4. Plan first; another session implements.

### Rule change these decisions make
Recorded as D-8 in `MASTER_PLAN.md` §3.3. It replaces the spec text named there and nothing more: two of REA's
file-reading commands, run by fixed code. REA's agent workflow, MCP server, and every tool that attaches to a program,
debugs, captures or changes files stay out. The rule against AI at runtime stands unchanged.

### Design choices already made; do not reopen without new evidence
| Choice | Reason |
|---|---|
| Ludoris ships a trimmed copy of REA | The two commands load 851 of REA's 11,457 files. The copy gives identical output (§3), is 4.4 MB zipped instead of about 57 MB, has no native code, and drops Frida and the native module. Some script text describing the unused tools remains |
| Ludoris ships Node.js 24.24.0 (`node.exe` only) | REA needs it and refuses some installed versions, including the one on this PC. 35 MB zipped, 87 MB unpacked |
| Ludoris finds the engine files itself, without REA's `inspect-desktop-application` | Two or three file names decide it, and that command returned 170 to 250 KB that is not needed |
| Ludoris finds the calls in IL2CPP code itself | REA gives names and addresses but no calls. A simple scan took 0.06 s; Ghidra took 193 s on the same 10 MB file |
| Ghidra is skipped for Unity and .NET games | The program it would read is a small launcher, so the result says nothing about the game |
| Explanations are fixed text, not a model | In tests, two local models mostly reworded facts Ludoris had already worked out. Fixed text is instant, repeatable, testable, and cannot invent anything |

---

## 3. What was tested on this machine (2026-12-23)

Test games: two self-made Unity 6000.0.58f2 builds of the project in Appendix A.

**REA 7.1.0 with Node.js 24.24.0**

| Command and input | Time | Output | Result |
|---|---|---|---|
| `inspect-managed-members`, 8 KB game DLL | 1.1 s | 98 KB | 12 types, 21 methods, 35 calls, real names |
| Same, 4.6 MB `mscorlib.dll`, default limits | 1.8 s | 1.3 MB | **`partial`: 0 methods, 0 calls**, exit code 0 |
| Same, metadata limit raised to 4 GiB | 6.6 s | 141 MB | complete: 27,495 methods, 81,038 calls |
| Same, plus `--filter-output` (types and calls) | 5.7 s | 31 MB | works |
| 10 MB editor DLL, limit raised, no filter | 13.7 s | 365 MB | complete: 56,006 methods, 268,873 calls |
| `inspect-il2cpp-metadata`, names only | 0.6 s | 2.9 MB | works |
| Same, linked to `GameAssembly.dll` | 1.0 s | 5.6 MB | 16,299 methods, metadata version 31 |
| Random bytes as metadata | 0.4 s | 2.8 KB | exit code 1, JSON `code: "unsupported_target"` |
| Native DLL given to the managed reader | 1.1 s | 2.1 KB | **exit code 0**; has to be detected from the content |

- **Trimmed copy:** 956 files, 18 MB, no `.node`, `.dll` or `.exe`. It was compared with full REA in eight cases: small DLL,
  4.6 MB DLL with default limits, the same with the raised limit and filter, IL2CPP linked, IL2CPP names only, random bytes,
  a native DLL, and a missing file. Exit codes and output were **identical** in all eight.
- Those runs of the trimmed copy used the full lock-down planned in WP2: a minimal environment, `--permission`, reads
  limited to the copy and the inputs' folders, writes limited to the work folder. `--allow-addons` and `--allow-worker` were
  not needed. Node itself refused a child process and a write elsewhere.
- REA's IL2CPP report is capped at 64 MiB and this cannot be raised. At the fixture's ratio (2.3 bytes of report per byte
  of metadata) that is about 28 MB of metadata when linked, or about 55 MB for names only. **Larger games will exceed it.**
- REA contacts the npm registry for update notices unless `NO_UPDATE_NOTIFIER` is set. It writes to a cache in the home
  folder unless `--no-retain` is given.

**Call scan** (a throwaway Python version): 11,869 distinct function addresses, 30,623 calls, 0.06 s.

**Not tested. Treat each as unknown until measured:** REA's peak memory; metadata versions other than 31 (they may load
files the trimmed copy lacks); any commercial game; very large IL2CPP games.

---

## 4. How it fits together

```
"Deeper analysis" (player confirms they are authorized; game not running; no recording)
   |
   GameCodeAnalyzer : IDeepAnalyzer
   |- detectCodeLayout(exe)          file names only
   |- UnityMono / DotNet -> REA managed reader  --.
   |- UnityIl2cpp -> REA metadata reader + call scan --> CodeGraph -> rules -> InspectionEvidence rows
   '- Native -> GhidraAnalyzer (as today)
                                                          |
                              stored with the inspection, shown under "Structure and evidence"
                                                          |
   explainArea(): fixed text written by Ludoris, made when the page is shown, not stored
```

`InspectionService` keeps its flow and refusals (authorization, protector markers, hash, deferral during capture).

---

## 5. Work packages

Do them in this order. Each ends with: tests pass in Debug and Release (ASan too for WP2 and WP3), both check scripts OK,
status file updated with real numbers, commit, push.

### WP1. Make "Deeper analysis" usable
**Problems.** (1) The button is greyed out because Java is not found, and the app has no setting for either folder.
(2) Results appear as `deep.api_refs.allocator` under "Program header", with near-identical conclusions repeated.
(3) The user guide does not mention the feature.

**Do**
- Add preference `deep.java_path` (`nullableStringPref`, group `deep`, 1024). Pass it as `GhidraOptions::javaHome` in
  `makeAnalyzer` (`src/desktop/profile_pages.cpp`) and in `src/cli/commands/inspect.cpp`.
- Preferences page: a "Program analysis tools" panel with a row each for Ghidra and Java. Each shows the folder in use and
  its version, or what is missing, with "Choose folder…" and "Clear". Validate with `discoverGhidra` and `resolveJdk`
  before saving. If the chosen folder is not an installation but has exactly one child that is, use the child: JDK ZIPs
  unpack to a nested folder.
- The unavailable note on the profile page links to that panel.
- `game_profile.cpp`: names for the five deep rule ids (`allocator` "Memory functions called in code", `graphics`
  "Graphics start-up in code", `file_io` "File functions called in code", `thread` "Thread functions called in code",
  `sync` "Wait functions called in code"). Evidence with source `ghidra` goes in a group "Program code (Ghidra)", with
  items such as `VirtualAlloc: 4 functions`. Show one conclusion per area, not one per function.
- Old inspections must show the new labels too, because labels are applied on display.
- User guide: a "Deeper analysis" section covering what it reads, how to set it up, how long it takes, and the limits.

**Tests.** Label and grouping tests on stored `ghidra` rows; nested-folder choice (none, one, two candidates);
preference round trip; the preferences screenshot in the dev harness.

**Accept when**, using only the app's settings with neither `JAVA_HOME` nor `GHIDRA_INSTALL_DIR` set, the test renderer
can be analyzed and no raw rule id appears on any screen.

### WP2. Ship REA, and the runner for it
**Pinned file** `third_party/rea/rea.lock.json`, same style as the PresentMon lock:

| Part | Source | Check |
|---|---|---|
| `rea-agents` 7.1.0 (MIT) | `https://registry.npmjs.org/rea-agents/-/rea-agents-7.1.0.tgz` | sha512 (base64) `hUVnKHWF5V2E6S8qFzNsCb80Zy4agVynuv1+4ZzHV0Wt8vVZx2M3OESjrOKORLi5fPYysCnWhAoz4mh+obBkFg==` |
| Node.js 24.24.0 win-x64 | `https://nodejs.org/dist/v24.24.0/node-v24.24.0-win-x64.zip` | sha256 `97cde0e6f2bfc44422cdb37ea507ca06f257b8bd70852ee532d44684e46561fc` |
| `node.exe` inside it | | sha256 `48d1892809ac34d21aed7b21b3fbf6d6a4273b34a6637215e02f2d8fcefcb38e` |

**Get it.** `tools\bootstrap-rea.ps1` downloads, verifies and unpacks both to `external\rea\` (add to `.gitignore`). The
tarball bundles its dependencies, so unpacking should be enough; the tests in §3 used an
`npm install --ignore-scripts --omit=optional` tree, so check once that the two match. Never run package install scripts.

**Trim it.** `tools\trim-rea.ps1` writes the file list `third_party/rea/files.txt`, which is committed; the files are not.
- Run both commands with every option Ludoris uses (`--type` was not in the test) over all cases, success and failure, with a Node `--import` hook (`registerHooks` from
  `node:module`) that records every file loaded. Unit fixtures for other metadata versions, if REA's repository has usable
  ones, belong in this set.
- Add `dist/cli-runtime/cli.js`: the launcher checks that it exists but does not load it, and stops without it. (The tested copy also held `dist/mcp/main.js` and `mcpDoctor.js`; leave them out and retest.)
- Add every `package.json` above a listed file, all licence and notice files beside those, and REA's `LICENSE`,
  `THIRD_PARTY_NOTICES.md` and `licenses\`.
- Fail if the list contains a `.node`, `.dll` or `.exe`.
- Copy files unchanged. If REA reports a module as missing at runtime, treat it as a Ludoris packaging fault with its own
  message, not as "this game is unsupported".

**Ship it.** CMake installs to `collectors\REA\{node.exe, NODE_LICENSE.txt, package\…, rea.lock.json}`, next to PresentMon.
Dev builds use `external\rea\` through the same layout. `package.ps1` requires these files, checks `node.exe` against the
lock and every REA file against hashes made while trimming, and skips them in the DLL import check as it does for PresentMon.
Expected ZIP: about 54 MB, up from 14 MB.

**Licences.** The npm packages in the copy declare MIT, ISC, BSD or Apache-2.0; none declares GPL. `@bufbuild/protobuf` and
`saxes` have no licence file in their folders, so take their texts from REA's `licenses\` or upstream. Add REA, Node.js and
the bundled packages to `THIRD_PARTY.md` and `THIRD_PARTY_NOTICES.txt`. If reading the notices shows a source-offer duty for
anything actually shipped, stop and ask the user.

**Move** `OwnedProcess` from `src/capture` to `src/platform` in its own commit, with no behavior change, so that
`inspection` can use it. Add an optional explicit environment block and an optional priority class to its options.

**Runner** `src/inspection/rea/rea_runner.{h,cpp}`
```cpp
struct ReaInstall { std::filesystem::path home, node, script; std::string reaVersion, nodeVersion; };
Result<ReaInstall> discoverRea(const std::filesystem::path& appDir);   // checks versions and the node.exe hash

struct ManagedRequest { std::filesystem::path assembly; std::string sha256; };
struct Il2cppRequest  { std::filesystem::path metadata, binary; std::string metadataSha256, binarySha256; bool link; };

class IReaRunner {   // tests supply their own
public:
    virtual ~IReaRunner() = default;
    // Streams the child's stdout into `sink`. The sink returns false to stop.
    using Sink = std::function<bool(std::string_view)>;
    virtual Result<ReaRun> run(const ManagedRequest&, const Sink&, std::stop_token) = 0;
    virtual Result<ReaRun> run(const Il2cppRequest&, const Sink&, std::stop_token) = 0;
};
```
There is deliberately no "run any command" function: the two request types are the allow-list.
If the files are missing or altered, the feature reports itself unavailable and the rest of Ludoris is unaffected.

Command line:
```
node.exe --max-old-space-size=<MB> --permission --allow-fs-read=<REA folder> --allow-fs-read=<each input>
  --allow-fs-write=<work dir> package\scripts\rea.mjs
  inspect-managed-members <dll> --max-metadata-representation-bytes 4294967296 --detail complete --json --no-retain
    --filter-output subject,operation,evidence_format,normalized_result.coverage,normalized_result.types,normalized_result.call_edges
  | inspect-il2cpp-metadata <dat> [--binary <GameAssembly.dll>] --detail complete --json --no-retain
```
- This lock-down worked in the tests, with read access given per folder. Try single files first and fall back to the
  file's folder. Do not add `--allow-addons`, `--allow-worker` or `--allow-child-process`.
- Environment: built from nothing. `SystemRoot`, `PATH` (System32 only), `NO_UPDATE_NOTIFIER=1`, and `TEMP`, `TMP`,
  `HOME`, `USERPROFILE`, `APPDATA`, `LOCALAPPDATA` all set to the work dir. Never pass on `NODE_OPTIONS`.
- Work dir: a private folder under the data root's `Tmp`, removed afterwards on every path including cancel.
- Limits: 120 s per file, 5 min per analysis, 512 MiB of stdout, below-normal priority. Heap is the smaller of 8192 MB
  and half the free RAM; below 2048 MB refuse with a reason.
- Parse with nlohmann's SAX interface while reading. Never hold the whole output in memory.
- Hash the inputs in Ludoris and require REA's `subject.identity.sha256` (and `binary.artifact.sha256`) to match.
  Require `evidence_format == 2` and the expected `operation`.
- Outcomes: exit 1 with `unsupported_target` is `Unsupported` with a plain reason. Exit 0 with coverage other than
  `complete`, or with no methods, is *incomplete*, never "nothing found". Anything else is a failure with the stderr tail.

**Tests.** A small self-owned child program stands in for Node: huge output, no output, bad JSON, wrong hash, hang, cancel,
non-zero exit, `partial` coverage. Label `rea_real`, skipped with a message when `external\rea` is absent: the
trimmed copy against full REA in the eight cases of §3; both commands on the fixtures; no file
created outside the work dir; no TCP connection owned by the child during a run (`GetExtendedTcpTable`); peak memory recorded.

**Accept when** the 10 MB case completes or stops at a stated limit, and Ludoris's own memory growth stays under 500 MB.

### WP3. Turn the results into evidence
New folder `src/inspection/gamecode/`.

**a. `code_layout`**: `detectCodeLayout(exe)` returns a kind and the files to read.
- `UnityIl2cpp`: `GameAssembly.dll` beside the program and `<stem>_Data\il2cpp_data\Metadata\global-metadata.dat`.
- `UnityMono`: `<stem>_Data\Managed\*.dll`. Skip framework assemblies: `mscorlib`, `netstandard`, `System*`, `Mono.*`,
  `Microsoft.*`, `UnityEngine*`, `Unity.*`. Read `Assembly-CSharp*.dll` first, then the largest others; at most 12 files,
  64 MB each. List skipped game assemblies in a note.
- `DotNet`: the program is managed (`PeInfo::isManaged`), or `<stem>.dll` beside it is.
- Otherwise `Native`.
- Never read Unity's `*_BackUpThisFolder_ButDontShipItWithYourGame` folder. Nothing shows it matches the build.

**b. `code_graph`**: methods (`assembly`, `type`, `name`, optional `rva`) and calls, from either reader.
- Mono: join `method-def` targets by token within a file, because the printed target name omits the outer class of nested
  types. Join `member-ref` targets across files by full type and method name.
- IL2CPP: `methods[i]`, `method_addresses[i]` and `types[declaring_type]` give name and address. Images whose names match
  the framework list above are framework code.
- Credit compiler-made classes to the function that caused them: `Outer.<LoadChunk>d__0.MoveNext` is
  "ChunkStreamer.LoadChunk (coroutine or async)"; `<>c` and `<>c__DisplayClass*` lambdas `<Name>b__*` belong to `Name`.

**c. `il2cpp_calls`**: a native scan with the existing `ByteSource` and `rvaToFileOffset`.
- Function ranges come from `.pdata` (exception directory). Follow chained unwind entries so that split-off parts count
  toward their main function. `PeInfo` does not expose this directory yet; add it to `pe_parser` with bounds checks.
- In each game-code function, for bytes `E8` and `E9`, accept a target only if it is exactly the start of a known method.
- One address can carry many names, because identical functions are merged (139 for one address in the fixture). If the
  names do not all lead to the same rule, drop the call and count it as ambiguous. Never pick a name.
- Calls through pointers, interfaces, generic instances and inlined code are not seen. State this in every IL2CPP result.

**d. Rules** `rules/code_rules.json`, embedded and versioned like `inspection_rules.json`. Each has an id, family, label,
area, exact targets (full type and method), and one plain sentence about what the function does, taken from Unity or .NET
documentation. Starting set:

| Area | Families (examples of targets) |
|---|---|
| Memory | forced cleanup (`System.GC.Collect`, `Resources.UnloadUnusedAssets`); object creation (`Object.Instantiate`, `GameObject..ctor`); reuse pools (`UnityEngine.Pool.*`, `ArrayPool.Rent`) |
| Asset streaming | loads that wait (`File.ReadAllBytes`, `AssetBundle.LoadFromFile`, `Resources.Load`, `SceneManager.LoadScene`, Addressables `WaitForCompletion`); background loads (the `Async` forms) |
| Threads | own threads (`Thread.Start`); shared pool (`ThreadPool.QueueUserWorkItem`, `Task.Run`); Unity jobs (`IJobExtensions.Schedule`) |
| Synchronization | locks (`Monitor.Enter`); waits (`Thread.Sleep`, `Task.Wait`, `Thread.Join`, `JobHandle.Complete`) |
| Game loop (new) | frame pacing (`Application.set_targetFrameRate`, `QualitySettings.set_vSyncCount`); resolution scaling (`ScalableBufferManager.ResizeBuffers`); scene searches (`GameObject.Find`, `Object.FindObjectsOfType`) |

Add `EvidenceArea::GameLoop` and a "Game loop and frame pacing" area in `game_profile.cpp`. The database column has no
fixed value list, so no migration is needed. Do not add these facts to `GraphicsApi`: `staticCorroboration` and the
graphics card on the profile page use that area.

**e. Per-frame code.** Entry points are `Update`, `LateUpdate`, `FixedUpdate`, `OnGUI`, `OnRenderImage` in Unity, and
`Update` or `Draw` with a `GameTime` parameter in XNA-style games (that parameter needs `normalized_result.methods`,
which the filter removes; run once more with `--type` for the candidate classes only).
- *Confirmed* when the class's constructor chain reaches `UnityEngine.MonoBehaviour..ctor`; otherwise "named like".
- Search breadth-first through game code only, at most 4 calls deep, and keep the shortest path.
- Coroutines and async functions are not per-frame code.

**f. Evidence rows.** `source = "game_code"`, `ruleId = "code.<family>"`, `moduleName` = assembly or `GameAssembly.dll`,
`rva` where known. `observed` is the path, such as `EnemySpawner.Update > CacheTrimmer.TrimNow > GC.Collect`.
- `strong`: the call is in the file and, where the row claims per-frame, the class is confirmed. Otherwise `weak`.
- At most 12 rows per family, per-frame first, then shorter paths, then name. Store full counts in `details`.
- Conclusions say "can reach" or "contains a call to". Never "causes", "slow" or "stutter".
- Names are untrusted: remove control and text-direction characters, cut at 160 characters, show as plain text.
- If 40 % or more of the game's own class names are one or two characters or unprintable, report "names are scrambled in
  this build" and give counts only.

**g. IL2CPP size fallback.** If the linked report is refused for size, run names only and report class and function counts,
stating that calls could not be read. If that fails too, report unavailable. Test this path with a stand-in runner.

**h. `GameCodeAnalyzer : IDeepAnalyzer`** chooses the reader. Extend `capabilityStatus` to take the executable, so the page
can give the reason for *this* game (REA files damaged, Ghidra not set up). Refuse while the game is running: pass in a check
built on the capture module's process lookup, so `inspection` does not depend on `capture`.

**Tests.** Unit tests on small hand-written JSON and PE inputs (corrupt `.pdata`, chained entries, shared addresses,
nested classes, call cycles, depth limit, scrambled names, hostile names). The table in Appendix A is the acceptance test
for both fixtures. Truncated-input tests under ASan.

### WP4. Explain it, and show it in the app and the command line
**Explanations.** `src/application/code_explain.{h,cpp}`: a pure function from an area's evidence to one to four short
sentences. No Qt, no storage, no migration; made when the page is shown, so better wording reaches old inspections too.
- Each rule in `code_rules.json` carries its plain meaning, for example "makes the game wait while unused memory is cleaned
  up". Sentences fill in the class or function names from the evidence.
- Write for a player who has never programmed. Function names go in brackets after the plain words.
- Combine related facts: per-frame first, then other uses, then what limits the reading. Name at most two examples, then
  "and N more".
- "Can" and "contains", never "does", "causes", "slow" or "stutter". No advice and no performance claims.
- Cover every area for every game, including imports and Ghidra results, so native games get readable text too.
- Nothing found says so and adds that this is not proof of absence.

Example, for the Mono fixture's memory area:
> Code that runs every frame (`EnemySpawner.Update`) can start a full memory cleanup, which makes the game wait until it
> finishes. The same code can also create new objects. These files show that this can happen, not how often it does.

**Tests.** Exact text for both fixtures; every rule has a meaning; a word check over all templates for the banned terms;
singular and plural; very long and hostile names; an area with only weak evidence says "may".

**App and command line**
- The "Deeper analysis" text depends on the game: Unity and .NET, "Reads the game's own code files. Usually takes
  seconds."; native, the current Ghidra text. Keep the authorization question on every run. Add that some games' licence
  terms forbid this kind of analysis and that the choice is the player's.
- "Structure and evidence": the explanation above the references; the new area, a group "Game code", per-frame paths first, and a line with coverage ("12 of 14
  assemblies read", "calls the compiler inlined are not visible").
- `inspect --deep` in the CLI uses the same analyzer; JSON output gains the rows without changing existing fields.
- Add dev-harness screenshots for: Mono result, IL2CPP result, native game, encrypted metadata. Check 100 % and 150 %
  scaling and keyboard use.

### WP5. Documents, package, release check
- Update `user-guide.md`, `LIMITATIONS.md`, `THIRD_PARTY.md`, `architecture.md`, `cli.md`, `live-game-testing.md`, and
  `docs/package/README.txt`. The statements that Ludoris uses no AI, cloud or network stay true; keep them. Mention that REA
  is a tool made for AI agents, and that Ludoris uses only its file readers, without any agent.
- `docs/validation/game-analysis.md`: measured times, memory, coverage and failures.
- `package.ps1`, then `smoke.ps1` extended to run both REA commands from the extracted ZIP, in a folder whose path contains
  spaces and non-English letters.
- Full suites in three presets, `e2e.ps1`, `ui-lifecycle.ps1`.

**Live test, by the user only:** one Unity Mono game, one Unity IL2CPP game, one Unreal game. Record the engine and version,
what was found, coverage, time, and whether the explanation was right and useful. Results from a real game are never committed.

---

## 6. Risks

| Risk | Handling |
|---|---|
| Large IL2CPP games exceed REA's 64 MiB report cap | Names-only fallback, clear message. If the user's games hit it often, consider reading the metadata in Ludoris |
| REA changes its output | Exact version pin; strict checks; upgrade only on purpose, with the fixtures |
| A game's licence forbids analysis | Authorization question on every run; the user decides |
| Anti-cheat software objects | Files are read only while the game is closed; nothing attaches to a process |
| Node's permission lock does not restrict the network | Only two local commands; update notices off; a test watches for connections |
| The trimmed copy lacks a file some game needs | Reported as a packaging fault; add the case to the trim run and rebuild |
| Antivirus software flags the shipped `node.exe` | It is the unmodified official file, checked by hash. Note any report in `LIMITATIONS.md` |

## 7. Left out, on purpose
- Ghidra on `GameAssembly.dll` with REA's names. REA can write the name file, but one 10 MB file took over 3 minutes and
  the call scan already gives the calls needed.
- Godot archives and Unreal assets: REA lists or detects them, but this says little about how the game runs.
- Linking CPU samples to function names. This is the step that could show which named function was busy during a slow
  frame, and is worth its own plan. It needs an elevated detailed recording.
- Any AI model, local or cloud. The user decided against it.

## 8. Questions for the user
None. Stop and ask only for the licence case in WP2 or the standing cases in `CLAUDE.md`.

---

## Appendix A. Fixture game and expected results

Commit the sources under `tests/fixtures/unity/` with `tools\build-unity-fixture.ps1`; never commit a build. Outputs go to
`out\fixtures\unity\{Mono2x,IL2CPP}`. Tests using them skip with a message when absent. Never start the built games: they
are only read. Commit `Assets/Scripts/Fixture.cs`, `Assets/Editor/Build.cs`, `Packages/manifest.json` and
`ProjectSettings/ProjectVersion.txt`; Unity makes the rest. Both builds together took 37 s:
`Unity.exe -batchmode -quit -projectPath <proj> -executeMethod FixtureBuild.All -logFile <log>`.

```csharp
// Assets/Scripts/Fixture.cs
using System.Collections; using System.Collections.Generic; using System.IO; using System.Threading; using UnityEngine;
namespace LudorisFixture.Memory {
    public sealed class ProjectilePool {
        readonly Stack<GameObject> free = new Stack<GameObject>();
        public GameObject Rent() { return free.Count > 0 ? free.Pop() : new GameObject("projectile"); }
        public void Return(GameObject o) { free.Push(o); }
    }
    public static class CacheTrimmer { public static void TrimNow() { Resources.UnloadUnusedAssets(); System.GC.Collect(); } }
}
namespace LudorisFixture.Streaming {
    public sealed class ChunkStreamer : MonoBehaviour {
        public IEnumerator LoadChunk(string p) { var r = AssetBundle.LoadFromFileAsync(p); yield return r; }
        public byte[] ReadBlocking(string p) { return File.ReadAllBytes(p); }
    }
}
namespace LudorisFixture.Threads {
    public sealed class PathfindingWorker {
        readonly object gate = new object(); Thread t;
        public void StartWorker() { t = new Thread(Loop); t.Start(); }
        void Loop() { lock (gate) { Thread.Sleep(1); } }
    }
}
namespace LudorisFixture.Gameplay {
    public sealed class EnemySpawner : MonoBehaviour {
        LudorisFixture.Memory.ProjectilePool pool = new LudorisFixture.Memory.ProjectilePool();
        LudorisFixture.Threads.PathfindingWorker w = new LudorisFixture.Threads.PathfindingWorker();
        void Start() { w.StartWorker(); Application.targetFrameRate = 60; }
        void Update() {
            var o = pool.Rent(); pool.Return(o);
            if (Time.frameCount % 600 == 0) LudorisFixture.Memory.CacheTrimmer.TrimNow();
        }
    }
}
```
```csharp
// Assets/Editor/Build.cs
using UnityEditor; using UnityEditor.Build; using UnityEditor.SceneManagement; using UnityEngine;
public static class FixtureBuild {
    public static void All() {
        var s = EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        var g = new GameObject("root");
        g.AddComponent<LudorisFixture.Gameplay.EnemySpawner>(); g.AddComponent<LudorisFixture.Streaming.ChunkStreamer>();
        EditorSceneManager.SaveScene(s, "Assets/Main.unity");
        PlayerSettings.productName = "LudorisUnityFixture"; PlayerSettings.companyName = "Ludoris";
        foreach (var b in new[] { ScriptingImplementation.Mono2x, ScriptingImplementation.IL2CPP }) {
            PlayerSettings.SetScriptingBackend(NamedBuildTarget.Standalone, b);
            var r = BuildPipeline.BuildPlayer(new[] { "Assets/Main.unity" }, "../" + b + "/LudorisUnityFixture.exe",
                                              BuildTarget.StandaloneWindows64, BuildOptions.None);
            if (r.summary.totalErrors > 0) EditorApplication.Exit(1);
        }
    }
}
```

| Fact | Mono | IL2CPP |
|---|---|---|
| `EnemySpawner.Update` reaches `GC.Collect` | yes, through `CacheTrimmer.TrimNow` | yes, directly (inlined) |
| `EnemySpawner.Update` reaches `Resources.UnloadUnusedAssets` | yes, through `TrimNow` | yes, directly |
| `EnemySpawner.Update` reaches `GameObject..ctor` | yes, through `ProjectilePool.Rent` | yes, directly |
| `ChunkStreamer.ReadBlocking` calls `File.ReadAllBytes` | yes | yes |
| `ChunkStreamer.LoadChunk` (coroutine) calls `AssetBundle.LoadFromFileAsync`, not marked per-frame | yes | yes |
| `PathfindingWorker.StartWorker` starts a thread | yes | yes |
| `PathfindingWorker.Loop` locks and sleeps | yes | yes |
| `EnemySpawner.Start` sets the target frame rate | yes | **not seen**; must not be reported as absent |
