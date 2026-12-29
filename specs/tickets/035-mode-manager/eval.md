# 035: Runtime mode manager: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: List and switch (covers FR-1, FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "mode list" "mode get" "mode set local"`
- **Expected**: `mode list` has `local`; `mode: local -> local ok` or a no-change note; `OK`.

### E-2: Switch with fake stacks (covers FR-2, FR-3, FR-5)
- **Type**: automated
- **Steps**:
  1. Host tests: two fake stacks A and B; switch A to B; B needs usb_otg while C holds it; B needs more PSRAM than free; A's stop never returns
- **Expected**: A stops before B starts; busy returns `ERR usb busy`; low memory returns `ERR no memory`; stuck stop forced after 5 s with the warning.

### E-3: No leak over 10 switches (covers FR-4, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 120 "status" "mode test-cycle 10" "status"`
- **Expected**: `mode test-cycle` (a debug command that switches between `local` and a built-in dummy stack) ends `OK`; `heap_int_free` within 8192 and `heap_psram_free` within 65536 of the first value; no reset.

### E-4: Switch time (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "mode test-cycle 1"`
- **Expected**: `ms=` in the `mode:` lines at most 3000.

### E-5: Persistence (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "settings set boot_mode last" "mode set local" "reboot"`
  2. `firmware/aka_walkman/tools/hwlog.sh 10 "mode get"`
- **Expected**: `local` after reboot.

### E-6: Source event (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show sources" "ui key enc push"`
- **Expected**: a `mode:` line appears.

## Edge case checks

(Edge cases are covered by the acceptance checks above.)

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-1, E-2 |
| FR-3 | E-1, E-2 |
| FR-4 | E-3 |
| FR-5 | E-2, E-4 |
| FR-6 | E-5, E-6 |
| NFR-1 | E-3 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
