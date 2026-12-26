# 004: Serial command console

**Status:** ready

## Summary
Component `aka_console` adds a line-based command console on UART0 (115200) with a registration macro so every feature can add commands, plus built-in `help`, `version`, `status` and `reboot`.

## Why
Hardware checks drive and read the board through this console. Without it workers could only read boot logs.

## User stories
- As a worker, I want to type commands and see `OK`/`ERR`, so that I can test features on the board.

## Functional requirements
- **FR-1**: `aka_console` runs a console task on UART0 at 115200 with prompt `aka> `. `AKA_CONSOLE_CMD(name, help, fn)` registers a command from any component without editing `main/`.
- **FR-2**: Every command prints its output and then exactly one result line: `OK` or `ERR <reason>`. Unknown commands print `ERR unknown command` .
- **FR-3**: Built-ins: `help` (all commands with help text), `version` (`version: fw=<x> idf=<y>`), `status` (`status: uptime_s=<n> heap_int_free=<n> heap_psram_free=<n> tasks=<n>`), `reboot` (prints `OK`, then restarts).
- **FR-4**: Lines up to 256 characters and up to 8 whitespace-separated arguments are accepted; quoted arguments (`"a b"`) are one argument. Longer lines print `ERR line too long`.
- **FR-5**: A host-testable parser `aka_console_split()` has tests for quoting, empty lines, 9 arguments and 257 characters.
- **FR-6**: Commands run strictly one after another; lines received while a command runs are queued (at least 16 lines, UART receive buffer at least 4096 bytes) and none is lost.
- **FR-7**: `cat <path>` prints at most the first 4096 bytes of a text file and `ls <path>` prints one `ls: <size> <name>` line per entry; a missing path prints `ERR not found`.

## Non-functional requirements
- **NFR-1**: Console output never blocks the audio tasks for more than 5 ms (uses its own low-priority task on core 0).

## Edge cases & error handling
- Log output from other tasks interleaves with console output only between lines, never inside a line.
- Binary garbage on the line: ignored until newline, `ERR bad input`.

## Out of scope
- Network console, history or tab completion

## Affected areas
- `firmware/aka_walkman/components/aka_console/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_console`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Prompt and result-line format are fixed so all later evals can grep them
