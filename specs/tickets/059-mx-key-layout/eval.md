# 059: MX key layout: previous, next, play/pause, menu: Evaluation

## Setup
All commands run from the project root.
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh` (it takes the board lock; `-f` flashes first). Exit 3 (`NO_BOARD`) means BLOCKED, not FAIL.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0, without compiler warnings in `main/` or `components/`
- Host tests exit 0, with the changed tests of this ticket: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build -j4 && ctest --test-dir $TMPDIR/host-build -j4 --output-on-failure`
- `firmware/aka_walkman/tools/format_check.sh` exits 0

## Acceptance checks

### E-1: Each switch, its key (covers FR-1)
- **Type**: automated
- **Steps**:
  1. `aka_input/host_tests/test_ladder.c`, `test_noisy_levels_press_the_right_keys`: ladder 0 at 520 and 640, ladder 1 at 520 and 640
- **Expected**: `AKA_KEY_MX1`, `AKA_KEY_MX4`, `AKA_KEY_MX2`, `AKA_KEY_MX3`, one press event each.

### E-2: Holding goes with the function (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests of `aka_input`: ladder 0 at 640 (SW2) for 800 ms
  2. Ladder 1 at 520 (SW3) for 800 ms, then ladder 1 at 640 (SW4) for 800 ms
- **Expected**: 1: `AKA_KEY_MX4` long, then `AKA_EVENT_LOCK_CHANGED` with `locked` true. 2: repeat events of `AKA_KEY_MX2`, then of `AKA_KEY_MX3`; no lock event.

### E-3: Names unchanged (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. `test_key_map.c` and `test_console.c` of `aka_input`, not changed by this ticket: `git diff --stat main...HEAD -- firmware/aka_walkman/components/aka_input/host_tests/test_key_map.c firmware/aka_walkman/components/aka_input/host_tests/test_console.c`
- **Expected**: Both tests pass; the diff is empty.

### E-4: Recovery key (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test `aka_ota/host_tests/test_slots.c`, not changed
  2. `git diff main...HEAD -- firmware/aka_walkman/components/aka_ota`
- **Expected**: 1: passes. 2: only comment lines differ.

### E-5: Docs and comments (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `grep -nE "SW[1-4]" docs/features.md`
  2. `grep -n "MX1" docs/ota.md`
  3. `git grep -nE "MX[1-4]" -- firmware/aka_walkman/main/board_pins.h firmware/aka_walkman/components/aka_core/include/aka_events.h firmware/aka_walkman/components/aka_input/aka_input_priv.h firmware/aka_walkman/components/aka_input/include/key_map.h firmware/aka_walkman/components/aka_ota/aka_ota_slots.c`
- **Expected**: 1: a table with SW3 previous, SW4 next, SW1 play/pause, SW2 menu/back, with their places. 2: the first mention names it as play/pause, bottom left. 3: no line contradicts the table in rd.md.

### E-6: No screen touched (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `git diff --name-only main...HEAD -- firmware/aka_walkman/components/screens firmware/aka_walkman/components/aka_ui`
- **Expected**: No output.

### E-7: With the fingers (covers FR-1, FR-2, FR-4)
- **Type**: human
- **Steps**:
  1. Play an album. Press top left, top right, bottom left, bottom right. Hold bottom right for a second, twice
  2. Switch the player on with the bottom left key held
- **Expected**: 1: previous track, next track, pause, menu; locked, then unlocked. 2: the recovery app starts.

## Edge case checks

### E-8: Two keys, failed read (covers edge:both, edge:joins, edge:failed)
- **Type**: automated
- **Steps**:
  1. `test_ladder.c`: `test_both_keys_of_a_ladder_are_delivered`, `test_a_second_key_joins_and_leaves`, `test_a_failed_read_changes_nothing`, with the new key ids
- **Expected**: Ladder 0 at 410 presses `MX1` and `MX4`. On ladder 1 (520, 410, 640) the events are `MX2` press, `MX3` press, `MX2` release. A failed read posts nothing.

## Regression checks
- The host tests of the untouched components pass (same command)
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1, E-6, E-7 |
| FR-2 | E-2, E-3, E-7 |
| FR-3 | E-3 |
| FR-4 | E-4, E-7 |
| FR-5 | E-5 |
| edge:both | E-8 |
| edge:joins | E-8 |
| edge:failed | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
