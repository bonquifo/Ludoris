# Mandatory implementation order and requirement traceability

This file supersedes any earlier design-first order. Use milestones and evidence in IMPLEMENTATION_STATUS.md. Do not create the production UI until G1 passes. Backend test CLI and fixtures are expressly in scope during B phases. One lead agent may execute serially; use parallel work only if the user explicitly authorizes and preserve dependencies.

| Phase | Implement | Exit criteria |
|---|---|---|
| B0 — environment and domain | Inspect C:\Ludoris, repo and instructions. Verify MSVC/CMake, dependency tooling, PresentMon release/rights, NVIDIA driver and environment. Choose pinned versions, licenses, capabilities, CLI, DTOs and error/time units. | Clean reproducible UI-free core/CLI build; test harness, status file and dependency manifests. No Qt/WPF/frontend coding. |
| B1 — local state and inventory (DB1/H1) | Repositories/migrations, profile and preferences, hardware discovery, adapter identity, local artifact store, import/export base. | Fresh/reopen/migrate DB tests, add/relocate/remove safety, actual inventory on host, unsupported probe. |
| B2 — static engine (S1) | Read-only file parsing, evidence, identity/invalidation and optional offline deterministic deep adapter. | Own PE fixture and real CLI inspection, cancel/fail; deep adapter tested where available or explicit capability reason. |
| B3 — collection (C1/C2) | Session state machine, preflight process/adapter selection, owned PresentMon integration, NVML/Win32 sampling, clock normalization, supported external detailed ETW path, buffering/loss + cleanup/recovery. | Actual test renderer traces, stop/discard/exit/negative tests, permission cases. No game launches automatically. |
| B4 — analysis (A1/A2) | Metrics, memory semantics, hitches, timeline, deterministic findings/evidence and controlled retest recommendation. | Unit fixtures, actual recorded session summary and evidence, timeline queries and offline replay. |
| B5 — comparison (P1/T1) | Conditions validation, A/B comparison, reference import, matched-run ranges and paired change model/holdout uncertainty, report/export and overhead tests. | Real full CLI workflow, numeric fixture validation, real retest, comparison and missing-evidence handling, all integration/quality tests. |
| G1 — backend completion gate | Review the mandatory gate in TESTING.md and record actual evidence for every requirement; fix failures before proceeding. | Core backend functional, tested, overhead characterized, documented optional limitations/capability states. No placeholders. |
| U1 — desktop UI | Implement all screens and shared application services; keep native responsiveness, layout prefs and accessibility. | Real game library/empty states, reports from saved captures, all controls wired. Review latest references. |
| U2 — gameplay lifecycle and review | Tray integration, stop/discard, lazy event updates, no overlay, charts/downsampling, finding details, comparison and preferences. Run full E2E plus visual screens and overhead in minimized mode. | Actual UI capture against owned renderer and no focus/injection background interference; tests pass. |
| R1 — release | Package native desktop, dependencies/license notices, developer/user instructions, requirements and validation report. Verify clean build and install/portable smoke tests where possible. | Launchable package, reproducible commands, status and limitations report. |

## UI implementation after G1

Use Qt 6 Widgets (unless existing justified equivalent). The reference designs specify product styling and interactions, not technology. A native resizable window must follow current mockups (dark graphite, lime accents, blue estimates, amber uncertainty). Use true controls and accessible keyboard focus. Use model/view architecture for filtering/sorting and grid/list virtualization; do not pre-create thousands of cover widgets or parse trace data on render. Charts query bounded viewport-aware downsampled data preserving spikes. Keep UI idle/minimized workload negligible. System tray panel user-invoked only, states Idle/Armed/Recording/Finalizing; stop/discard user action and no gameplay overlay. On close, if capture active, offer Stop & save, Discard, or explicit minimize to tray; never unexpectedly remain running. Preferences defaults match product brief. Missing covers use neutral fallback; allow user-provided art and local cache. Do not bundle third-party copyrighted art without rights; generated reference art is illustrative. No automatic game network lookup. Persist view/filter/sort choices as appropriate with search state; layout across restart required.

Render all screens (17 PDF plates, 20 PNGs) using actual DTOs, statuses and evidence from facade. The gray surrounding presentation layout, page navigation, footer and screen numbering of the catalogue are review aids, not application UI. Use UI concept screenshot plus product brief. Inspect rendered app at multiple sizes/DPIs, fix clipping/overflow, preserve typography, spacing and contrast, use native dialog semantics and focus management.

### Screen-to-service coverage

| Plate (see SCREENS.md) | Backend dependency & working control |
|---|---|
| 01 Grid / 02 List | ProfileService, PreferenceService, SessionService last summary; add, search/filter/sort, switch layout, open drawer, session history |
| 03 Add game | Native picker plus ProfileService/InspectionService; explicit scope & remember path, cancel, errors |
| 04 File inspection | InspectionService evidence and build, partial/unknown, links to hardware/structure/record |
| 05 Hardware | HardwareService snapshot, adapter selection, sources/capabilities |
| 06 Before you play | TestConditions editor and Prediction/Comparison service range or no matches, reliability, target, capture |
| 07 Capture setup | CaptureService preflight, scopes, settings, caps/deadline, arm/cancel |
| 08 System tray | CaptureService events and owned stop/save/discard; tray user invoked |
| 09 Session report | SessionService summary/timeline, stats, coverage, inspect/findings |
| 10 Trace inspector | Shared time-domain timeline query, evidence, range/zoom/event select and linked source records; absent channels shown unknown |
| 11 Findings and retest | DiagnosticService actual rule findings with causes/hypotheses; plan retest, persist conditions and capture |
| 12 Compare builds | ComparisonService hardware candidate picker and imported/recorded config references; measured point/range/no match, settings/target and differences |
| 13 Limited mode | Capability/error objects, safe offline access, no retry loop |
| 14 Privacy and overhead | Preference/MaintenanceService real retention, local-only, default off for background; stop/discard and purge |
| 15 Session history | SessionService real history, filter/selection, deletion/export, label detailed vs baseline |
| 16 Structure and evidence | InspectionService raw evidence IDs and source location, optional deep analysis availability |
| 17 Retest comparison | ComparisonService matched metrics and changed settings, limitations and repeat test |
| 18 Game overview | Profile detail + latest session, real report/profile actions, focus returns to originating item |
| 19 Filtered library / 20 No matches | Query-backed subset, reversible search/filter clear, no change to stored game data |

No placeholder buttons: action calls service, or explicitly disabled/safe unavailable with explanation. Teach real errors in UI; fixture/demo mode isolated from production and visually labeled. Ensure UI actions are not silently writing game settings or launching game. Defer expensive jobs until idle. No live overlay. Provide actual reports and optional JSON/CSV/HTML export using core service API.

## Release checklist

CMake presets/documented scripts for clean configure/build/test/UI/package, CLI --help, supported Windows version and NVIDIA driver/counter prerequisites. Include versioned app resources, licenses/notices, offline installer or portable ZIP using only redistributable components. Include necessary Qt runtime, SQLite, VC runtime prerequisite or redistribution as allowed. PresentMon adapter should pin tested release and document dependencies/permissions and license; no silent service installation. Ghidra optional discovery/setup instructions, no shipping unlicensed tools or forcing installs. App data stays in user directory. Uninstall only Ludoris files with appropriate retention choice. Test clean launch and smoke workflows. If signing unavailable, clearly state package unsigned; don't bypass OS protection. Write user guide with sample-free first-run steps, known game/driver/counter limitations, explanation of percentile convention and estimates, validation results, and how to gather a comparable run. No external uploads/account by default.

Final response to project owner: provide actual build/run/test commands, executable/package paths, evidence of backend gate and UI checks, remaining optional platform limitations, test counts, measured lightweight overhead on tested hardware and any deviations from requested design. Do not claim untested hardware, precise performance predictions, zero overhead or a finished feature if it is missing.
