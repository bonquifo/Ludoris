# Static game analysis

Requirement S1: implement a deterministic read-only file inspection workflow for user-selected, authorized Windows game installations. The objective is contextual evidence, not an exact reconstructed source tree, binary modification or a speculative FPS calculation.

## Selection and identification

- Use one selected EXE or explicitly selected install folder. Prefer explicit target executable when multiple candidates (launcher, game, crash reporter). Enumerate the chosen directory only, bounded depth/file count and size; do not automatically traverse junctions, symlinks, other drives, archives, protected files or unrelated libraries. Allow filtering and cancellation. Do not crawl the whole system. Accept Unicode and spaces in paths without launching executable.
- Validate the file is a PE image or return UnsupportedFormat. Get file identity using canonical path/file metadata and compute streaming SHA-256 of the chosen executable only on request. Record size, modification time, FileVersion/ProductVersion, original filename when available, architecture, timestamp (not guaranteed build date), signer status if queried without network, and an inspection timestamp. Avoid hashing gigabytes of assets during gameplay.
- If a file has changed since its last snapshot, mark the old inspection historical and create a new GameBuild on next inspection. Never merge sessions across hashes as exact matches unless the user explicitly accepts a documented version mismatch.
- Use Win32 version resource functions, optionally PE/COFF parsing via a maintained reader. Check all bounds and arithmetic before dereference. Guard DOS/NT headers, e_lfanew, signatures, optional header magic PE32/PE32+, section table, data directory and RVA-to-file mapping. Import and delay-import parsing should be bounded; handle malformed names/truncation. Never map/execute code as a DLL. Handle missing sections, packed/stripped binaries and file-access errors by recording partial evidence, not retrying invasively.

## Evidence extraction

Record observations with module name, file/hash, PE field/offset or metadata origin, specific observed value and rule version. Version the engine/signature table. Each detected API or engine is a clue, not guaranteed active. Examples:

| Observation | Permitted conclusion |
|---|---|
| d3d11.dll, d3d12.dll, dxgi.dll, vulkan-1.dll or opengl32.dll import | API referenced; active renderer unknown until corroborated by trace |
| Selected-folder UnityPlayer.dll or GameAssembly.dll and supporting data directory | Unity/IL2CPP-related artifacts present; version and actual code use may be unknown |
| Unreal-style module or package filenames and corroborating metadata | Possible engine; label weak evidence and avoid guessing versions |
| HeapAlloc, HeapFree, VirtualAlloc references/delay imports | Memory APIs referenced; allocations, rate and custom allocator not measured |
| ReadFile/CreateFile references or asset archives | File/asset access is possible; latency and streaming behavior unmeasured |
| Wait/SRW/critical section imports | Synchronization APIs referenced; contention or CPU bottleneck unknown |
| Vendor upscaling library file present | Technology available in installation, not necessarily enabled |

Show artifact counts and recognized file types, not their copyrighted contents. No large automatic asset extraction, strings dump, raw disassembly distribution or bypass of encryption/DRM. For ambiguous hints show candidate list and provenance. Use explicit Unknown if no evidence. Never classify a game as CPU/GPU/RAM bound from imports, executable size, engine name or resource metadata.

## Optional deeper offline analysis

The original REA idea should translate into deterministic analysis here. No agent or LLM dependencies. Implement an optional, discoverable adapter for a separately user-installed Ghidra headless analysis environment. Validate installation/version and permissions; do not install it automatically or execute the game. Only inspect a specifically authorized unprotected executable while the user is not recording. Run the verified Ghidra helper locally in a private temporary project with timeout and cancellation; no upload, network lookups or automatic symbol acquisition. Export bounded structured evidence about functions referencing observed allocator/graphics/file/thread APIs, call cross-references and module sections. Preserve names only where available; report address/RVA with executable hash and analysis confidence. Do not claim completeness about indirect calls, custom allocators, optimized, inlined or stripped functions. Keep recovered full text/source out of the product; link to evidence IDs and small metadata only. If missing/unavailable/unsupported, retain basic inspection and give reason. Do not attempt protection removal or debug a live game.

Validate optional adapter with a self-owned compiled test binary with known graphics and memory API references. Keep real and fixture outputs distinguishable. No partial function inference is a prerequisite for capturing an otherwise compatible game. Correlate recorded CPU sample instruction addresses with authorized module maps only when a compatible trace actually includes module/range information, hashes match and symbol provenance is known; ASLR means absolute addresses cannot be reused across runs. Do not obtain arbitrary game memory or bypass restrictions.

## Acceptance S1

Test against self-owned PE files, PE32/PE32+, delay imports, malformed/oversized/truncated files, absent executable, denied access, long paths, changed hash, multi-game selection and cancel. Record that no file content or timestamp was changed by inspection except normal filesystem access metadata outside the app's control. Assert every finding has evidence. CLI JSON output must contain real observations and explicit missing states; verify optional deep adapter or honest capability failure.
