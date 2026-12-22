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

More commands are listed here as each phase implements them.
