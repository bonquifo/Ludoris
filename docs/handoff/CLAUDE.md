# Ludoris — end-to-end implementation mandate (backend first)

You are the lead software engineer responsible for implementing Ludoris as a real, distributable Windows desktop application for PC gamers. Work in **C:\Ludoris**. This directory is the product source, build and test root. The handoff directory containing this file is the reference root and may be elsewhere. Resolve all relative reference links against this file. Inspect any existing repository and its instructions first, preserve existing work, and use the user's development environment. The handoff is a design/specification package, not existing application code.

## Objective

A player chooses an installed game, examines its executable and hardware profile, sees evidence-supported performance expectations, records a normal gameplay session, and learns what limited performance and why. The player can isolate a problem, compare comparable runs, test settings, and evaluate alternative hardware builds. Ludoris must connect static facts to real execution data without inventing behavior or promising exact FPS from an executable. Do not stop after creating a demo, designing screens or writing a plan.

Implement the **complete backend first**. Build, run and verify it via a headless CLI and automated tests. Only after the backend gate passes may you build the user-facing desktop interface against those same services. Design references remain authoritative for UX, but do not spend time implementing visual controls before their functionality exists.

## Read all requirements before coding

1. [Product scope and workflow](docs/ludoris/PRODUCT.md)
2. [Architecture and service contracts](docs/ludoris/ARCHITECTURE.md)
3. [Static file analysis](docs/ludoris/STATIC_ANALYSIS.md)
4. [Hardware inventory and runtime capture](docs/ludoris/RUNTIME_PROFILING.md)
5. [Metrics and memory analysis](docs/ludoris/METRICS_MEMORY.md)
6. [Diagnostics and evidence rules](docs/ludoris/DIAGNOSTICS.md)
7. [Performance prediction and comparisons](docs/ludoris/PREDICTION_ENGINE.md)
8. [Database, artifacts and interchange](docs/ludoris/DATABASE.md)
9. [Testing and completion gates](docs/ludoris/TESTING.md)
10. [Build order and screen-to-service matrix](docs/ludoris/IMPLEMENTATION_PLAN.md)
11. [Official technical references](docs/ludoris/REFERENCES.md)
12. [UI screen guide](docs/ludoris/SCREENS.md) and [all 17 plates](docs/ludoris/ui/Ludoris.pdf). Use the [interactive catalogue](docs/ludoris/ui/Ludoris.html) as the behavior reference and [small HTML source](docs/ludoris/ui/catalogue-source.html) to inspect the visual implementation. Review [Grid](docs/ludoris/ui/screens/01-my-games-grid.png), [List](docs/ludoris/ui/screens/02-my-games-list.png), and [drawer](docs/ludoris/ui/screens/18-game-overview.png); these are the latest designs. The artwork and logo are in ui/assets. There are 20 individual reference screens including interaction states.

## Non-negotiable product scope

- Gaming only. Windows 11 x64 first. NVIDIA discrete graphics only for the primary monitored GPU. CPU, RAM and storage can be from any manufacturer. Detect multiple GPUs and select the actual rendering adapter when attribution is possible; otherwise request selection or report ambiguity.
- No AI/ML models, LLM runtime, MCP clients, agent services or cloud dependency. Claude is the implementer. All runtime decisions and explanations are deterministic and reproducible.
- User-selected, authorized, read-only inspection. Start with PE metadata and deterministic engine/subsystem evidence. Provide a capability-gated deeper offline analyzer using Ghidra if installed and compatible; never treat missing symbols, imports or decompilation as proof of execution. Do not integrate REA's agent workflow in this version.
- Monitor only after an explicit arm/record request. The game is launched normally. No hooks, injection, debugger attachment, reads of arbitrary game process memory, custom kernel drivers, protection/anti-cheat bypass, input monitoring, screen recording, overlays, focus stealing, game or driver settings changes. No automatic startup or permanent polling by default. Stop owned collection on exit, cancel, time/resource limit or failure. No killing games. Do not silently install services, grant privileges or elevate.
- Keep data local. Do not upload binaries, process paths, system identifiers or traces. Provide a redacted export on request. No automatic hardware tuning.
- Make unsupported data explicitly unavailable. Do not expose static or board-level observations as per-game measurements. Show uncertainty and provenance for every finding and estimate.
- No hardcoded FPS, fake telemetry, random sensor values, stubbed diagnostics or placeholder controls in a production build. The mockup's games, images, figures and charts are illustrative only. Fixtures must live in separate tests/demo mode with conspicuous labeling.
- Respect permissions for installed games and system tracing. For development tests, use the self-owned test renderer. Request a suitable test game only when real-game validation is needed and not already authorized. Use supported external APIs without attempting to circumvent limitations.

## Execution contract

Follow the phase ordering and objective gates in IMPLEMENTATION_PLAN.md and TESTING.md. Maintain IMPLEMENTATION_STATUS.md at the project root as a living record with phase, requirement IDs, concrete files/commands, actual test results, supported/unsupported features and known limitations. Do not declare a milestone complete with generated design files, mock data, skipped critical tests or a green build alone. Run repeatable tests and fix failures; if hardware/API access blocks a function, implement capability probing and explicit unavailable states, document the exact blocker, and complete independent work. Do not claim hardware validation from a fixture. Document and present to the user any missing prerequisites preventing the core backend gate. Do not advance to UI work if core backend features remain unwired or unvalidated on the available test machine.

Default stack: native C++20, MSVC x64, CMake/CTest, SQLite, a Qt 6 Widgets desktop shell in the UI phase, supported Windows and NVIDIA APIs, and a pinned PresentMon console/library adapter. This is a concrete proposed architecture; use an existing suitable stack if present and document any necessary deviation before proceeding. Verify versions, packaging rights and driver behavior using current upstream docs. Do not silently replace deep functionality with UI approximations.

Deliver the actual application and storage migrations, real provider integrations, repeatable build scripts, tests and results, user and developer documentation, a distributable Windows package, and a status report covering every requirement. Preserve the reference handoff. Run the built program and validate end-to-end backend workflows before the UI is started, then repeat functional and visual checks on the finished product. Finish all phases within the available environment and report honest limitations.

## Start command

Begin by inspecting C:\Ludoris and preparing the backend build. Read the engineering documents in full and implement Phase B0. Continue through B1–B5, verify the backend gate, then implement U1–U2 and R1. Work through failures and test the actual path. Screens marked as limited/unavailable are supported product states, never excuses for unfinished controls. Do not merely respond with a proposal.
