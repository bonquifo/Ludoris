# Game code analysis: measured results (2026-12-23)

PC: Ryzen 9 9950X, 125.6 GiB RAM, NVMe, Windows 11 build 26300, not elevated. `x64-release`. Reader: REA 7.1.0 on
Node.js 24.24.0. No real game was analyzed; the built fixtures were only read, never started.

## Inputs
| Input | What it is |
| --- | --- |
| Unity Mono fixture | `tests\fixtures\unity`, built with Unity 6000.0.58f2, Mono2x |
| Unity IL2CPP fixture | the same project, IL2CPP (metadata version 31) |
| Damaged metadata | a copy of the IL2CPP fixture with the first 4 bytes of `global-metadata.dat` zeroed |
| Large assembly | Unity's `UnityEditor.CoreModule.dll` (10.2 MB) as `Assembly-CSharp.dll` in a made-up game folder |
| Native program | `ludoris-test-renderer.exe`, read with Ghidra 12.2 |

## `ludoris-cli inspect --deep`, whole run
| Input | Time | Result |
| --- | --- | --- |
| Unity Mono fixture | 1.1 s | 9 evidence rows, 1 of 1 code files read |
| Unity IL2CPP fixture | 1.1 s | 13 evidence rows, 15 functions scanned, 5 without unwind bounds |
| Damaged metadata | 0.5 s | failed: "This file's code cannot be read...", standard inspection kept |
| Large assembly | 12.9 s | 82 rows; 5,496 classes, 45,685 functions, 261,081 calls. Peak memory: reader 1.6 GB, Ludoris 108 MB |
| Native program | 33.3 s | 15 rows from Ghidra |

## Coverage against the fixture's known facts
All facts in Appendix A of `docs\plan\GAME_ANALYSIS_PLAN.md` are found on both builds
(`tests\gamecode\gamecode_real_test.cpp`). On IL2CPP the compiler inlined `CacheTrimmer.TrimNow`, `ProjectilePool.Rent`
and `PathfindingWorker.StartWorker` into their callers, so those chains are one step there, and `EnemySpawner.Start`
is also reported as starting a thread. The frame rate setting, which the plan expected might be missed, is found.

## Failures met while building it
- `ChunkStreamer.ReadBlocking > File.ReadAllBytes` was missed on IL2CPP: the function is a leaf with no unwind entry and
  ends in a jump. Such functions are now scanned for that final jump only.
- The structure page clipped its text in a 960x640 window, and cut long call chains off at the right edge. Both fixed.

## Release check
- Packaged ZIP: 52.7 MB, 992 files. `tools\smoke.ps1` passed from a path with spaces and non-English letters, including
  both REA commands on the fixtures.
- Full suites in `x64-release`, `x64-debug` and `x64-asan`: no failures. `tools\e2e.ps1` and both `ui-lifecycle.ps1`
  runs passed.

## Behavior checked
- The reader can read only the files named to it (Node `--permission`); no TCP connection belonged to it during a run;
  the game folder was unchanged afterwards (`tests\rea\rea_real_test.cpp`).
- The analysis is refused while the game is running.

## Not checked
- Any real game, any IL2CPP metadata version other than 31, a .NET (XNA or MonoGame) game from a real engine.
- Network access is not technically blocked for Node.js.
