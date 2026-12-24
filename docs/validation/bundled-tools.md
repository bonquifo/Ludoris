# Ghidra and Java shipped with Ludoris

Measured 2026-12-24 on this machine. Ghidra 12.2 and Eclipse Temurin JDK 25.0.5 (pins in
`third_party\ghidra\ghidra.lock.json`), trimmed by `third_party\ghidra\exclude.txt`.

## Size

| | Full, unpacked | Shipped, unpacked |
|---|---|---|
| Ghidra | 866 MB | 151 MB |
| JDK | 290 MB | 192 MB |

## The trimmed copies against full installations
Headless runs with Ludoris's own export script and watch list, full Ghidra and JDK against the trimmed ones, on
self-built programs only.

| Program | Functions | Watched APIs found | Result | Time, full / trimmed |
|---|---|---|---|---|
| `pe_fx_gfx.exe` | 109 | 8 | identical | 20 s / 16 s |
| `pe_fx_delay.exe` | 118 | 2 | identical | 18 s / 18 s |
| `ludoris-test-renderer.exe` | 1,245 | 15 | identical | 36 s / 35 s |
| `ludoris.exe` | 13,625 | 14 | identical | 202 s / 194 s |
| A program with the Microsoft runtime built in (`/MT`) | 1,090 | 11 | same counts; 10 runtime functions unnamed | 25 s / 24 s |

The application log had the same warnings and no new error in either.

The last row is why the Function ID databases are left out (76 MB of download): they only name Microsoft's own runtime
functions, never a game's, and no count Ludoris shows changes without them.

**JavaHelp cannot be left out.** Without `javahelp-2.0.05.jar` every analysis stops at start
(`NoClassDefFoundError: javax/help/UnsupportedOperationException`). It is GPL-2.0 with the Classpath Exception, so its
source is offered beside the package.

## What Ghidra writes
It leaves empty `<language>.sla.lock` files beside the processor definitions in its own folder, as a full installation
does. No shipped file changes (test `DeepRealTest.TheShippedGhidraAndJavaWorkWithNothingSetUp`). Its settings and
temporary files go to Ludoris's private work folder, as before.

## Not tested
32-bit and ARM64 games, any commercial game, a program folder that is read-only, and programs large enough to reach the
15-minute limit.
