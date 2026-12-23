# ludoris-cli reference

The CLI is the executable integration-test harness for the backend and shares all code paths with the desktop app.

## Conventions
- Machine-readable output is **one JSON document on stdout**. Progress, hints and warnings go to stderr.
- Envelope: `{"schema":"ludoris.cli/1.0","command":"...","ok":true,"data":{...}}`, or `{"schema":"ludoris.cli/1.0","command":"...","ok":false,"error":{code,subsystem,message,detail,retryable,remediation}}`. `detail` is included only with `--verbose`.
- A missing value is `null` with a status (`ok | unsupported | denied | not_collected | lost | invalid | ambiguous`). It is never `0`.
- Global options: `--data-dir <dir>` (portable or test data root), `--verbose`, `--version`, `--help`.
- Ctrl+C / Ctrl+Break request an orderly stop; commands release owned resources before exiting.

## Exit codes
| Code | Meaning |
|---|---|
| 0 | ok |
| 1 | internal error |
| 2 | usage or validation error |
| 3 | unavailable: capability, permission or prerequisite missing |
| 4 | I/O or collection error |
| 5 | canceled |

## Error codes
`invalid_argument`, `validation_failed`, `not_found`, `already_exists`, `unsupported`, `denied`, `unavailable`, `io_error`, `disk_full`, `canceled`, `internal`, `store_busy`, `schema_newer_than_app`, `migration_failed`, `parse_error`, `unsupported_format`, `limit_exceeded`, `schema_mismatch`, `rights_denied`, `session_conflict`, `provider_failure`, `overflow`, `ambiguous`, `timeout`, `integrity_error`, `build_changed`, `path_unsafe`, `invalid_state`, `deferred`.
These names are stable. The mapping to exit codes is in `src/cli/exit_codes.h` and is covered by a unit test.

## Commands
| Command | Phase | Notes |
|---|---|---|
| `doctor` | B0 | build info, OS facts, clock pairing, token privileges |
| `hardware snapshot [--game-path P] [--adapter K]` | B1 | one-shot inventory; prints, stores nothing |
| `hardware save [--game-path P]` | B1 | collects and stores an immutable snapshot (uses the `hardware.selected_adapter` preference) |
| `hardware snapshots [--id ID] [--page-size N] [--cursor C]` | B1 | list stored snapshots (newest first) or show one |
| `hardware adapters` / `hardware choose --adapter K` / `--clear` | B1 | list adapters with stable PCI keys and NVML mapping quality; store the chosen adapter as a preference |
| `hardware capabilities` / `hardware explain <id>` | B1 | probe every capability once; explain why one is unavailable and what the user can do |
| `games add <path> [--title T] [--exe P] [--consent-save-path]` | B1 | add by `.exe` or by folder (several candidates are returned for the user to choose, never auto-picked). The path is stored only with consent. |
| `games list [--search --sort --filter --page-size --cursor]` | B1 | keyset-paged; sort `recent_activity|name|avg_fps|one_pct_low|last_capture`; filter `all|with_reports|inspected|added_only|missing` |
| `games info|rename|relocate|remove|set-art|validate` | B1 | game folders are only ever read; `remove --retention keep_reports|delete_all` |
| `games evidence <id> [--subsystem S]` | B2 | stored static evidence of the latest inspection |
| `inspect --game ID [--path P] [--no-hash] [--no-folder-scan] [--deep --confirm-authorized]` | B2 | read-only static inspection (PE structure, imports, version resource, Authenticode, install folder); never starts the game |
| `prefs list|get|set|reset` | B1 | 18 validated preferences |
| `maintenance usage|purge|check|recover` | B1 | `purge` is a dry run unless `--confirm`, and is refused (`session_conflict`) while a capture is active |
| `capture preflight|start --game ID [--conditions JSON|@file] [--route R] [--attach-pid P] [--limit-seconds N] [--detailed --accept-system-trace]` | B3 | waits for a game you start yourself; never launches it; Ctrl+C stops and saves |
| `sessions list|show|recover|crosscheck` | B3-B5 | `crosscheck --external <csv>` compares with a PresentMon or FrameView log you recorded |
| `sessions analyze|metrics|timeline|findings|explain|evidence|delete` | B4 | offline analysis; `delete` needs `--yes` |
| `sessions retest-plan <id>` | B5 | what to keep the same, what to state and which reversible change to try |
| `sessions export <id> --format json|csv|html --out P [--include-paths]` | B5 | redacted by default; CSV writes frames and `<name>.sensors.csv`; never overwrites; never writes into a game folder |
| `compare --baseline ID --candidate ID [--out P --format F]` | B5 | measured deltas and a field-by-field mismatch matrix; no causal claim from one pair |
| `estimate --config JSON|@file --conditions JSON|@file [--target-fps N] [--out P --format F]` | B5 | see "Estimates" below |
| `estimate show|reproduce <id>` | B5 | `reproduce` recomputes from the stored source runs |
| `references list --target ID | --game ID` / `references export <id> --out P` | B5 | `ludoris.reference/1.0` records |
| `import --file P [--game ID]` | B5 | stored as imported and unverified; all or nothing; 64 MiB cap |
| `doctor --idle-check` | B5 | also lists this process's threads and whether any capture is active |

## Estimates
`--config` is `{"game": id, "baselineSession"?: id, "method"?: "auto"|"observed"|"paired_scaling", "hardware"?: {...}}`.
`hardware` starts from the baseline run (or the newest local run); `"fromSession": id` takes another run's hardware, and single values (`gpu`, `gpu_vram`, `cpu`, `ram_capacity`, `ram_speed`, `ram_modules`, `storage_class`, `storage_link`, `form_factor`) can be overridden with text. `--conditions` is a `ludoris.conditions/1.0` object.

| Status | Meaning |
|---|---|
| `measured_reference` | runs of exactly this configuration exist: 1-2 are shown as points, 3 or more as median and range |
| `estimated` | one component change, scaled from at least 3 training pairs and checked on at least 1 held-out pair |
| `mismatch` | the closest runs differ in version, collector or hardware variant |
| `insufficient_evidence` | no number; `missingEvidence` lists what to record |

No status ever derives a frame rate from hardware specifications.
