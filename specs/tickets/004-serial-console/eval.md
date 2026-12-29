# 004: Serial command console: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: help and version (covers FR-1, FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10 "help" "version"`
- **Expected**: output contains `version: fw=`, `idf=v6.1`, the commands `help`, `version`, `status`, `reboot`, and two `OK` lines.

### E-2: status (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10 "status"`
- **Expected**: line `status: uptime_s=` with `heap_int_free=` above 100000 and `heap_psram_free=` above 8000000.

### E-3: Unknown and long lines (covers FR-2, FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10 "nosuchcmd" "$(python3 -c 'print("x"*300)')"`
- **Expected**: `ERR unknown command` for the first; `ERR line too long` for the second.

### E-4: reboot (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "reboot"`
- **Expected**: log shows `OK`, then a second `aka_walkman: boot ok` within 6 s.

### E-5: Parser host tests (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Run host tests, filter `console`
- **Expected**: quoting, empty line, 9 args (rejected), 257 chars (rejected) all pass.

### E-6: Console cost (covers NFR-1)
- **Type**: automated
- **Steps**:
  1. Host test reads the task configuration constants of `aka_console`
- **Expected**: console task priority is below 5 and it is pinned to core 0.

### E-8: Queued lines and file commands (covers FR-6, FR-7)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "version" "version" "version" "ls /assets" "cat /assets/core/version.txt" "cat /nosuch"`
- **Expected**: three `version:` lines, at least one `ls:` line, the file content, and `ERR not found` for the last command.

## Edge case checks

### E-7: Bad input (covers edge:garbage)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10 "$(printf '\x01\x02\xff\xfe')"`
- **Expected**: `ERR bad input` or `ERR unknown command`, board stays up (no reset).

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-3 |
| FR-3 | E-1, E-2, E-4 |
| FR-4 | E-3 |
| FR-5 | E-5 |
| FR-6 | E-8 |
| FR-7 | E-8 |
| NFR-1 | E-6 |
| edge:garbage | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
