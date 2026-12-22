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
| Command | Status |
|---|---|
| `doctor` | implemented (B0): build info, OS facts, clock pairing, token privileges |

More commands are listed here as each phase implements them.
