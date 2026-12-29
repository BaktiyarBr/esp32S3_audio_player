# 039: Multi-room playback (AirPlay 2 groups with PTP timing): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Offset log (covers FR-2)
- **Type**: human
- **Steps**:
  1. Make a group of two speakers (this player and another AirPlay 2 speaker or a second board) and play for 10 minutes
- **Expected**: `airplay: ptp offset_us=` lines stay within ±2000 after the first minute.

### E-2: Listening sync (covers FR-1, FR-3)
- **Type**: human
- **Steps**:
  1. Play a drum track on both speakers placed side by side
- **Expected**: no audible echo or flanging; no clicks from drift correction.

### E-3: Join and leave (covers FR-1, FR-4)
- **Type**: human
- **Steps**:
  1. Remove the player from the group and add it again
- **Expected**: playback stops and resumes; no reboot; `Group` shown in the status bar.

### E-4: Drift correction limits (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test of the correction controller with offsets of 1 ms, 10 ms and 50 ms
- **Expected**: correction never exceeds ±200 ppm; offset converges below 2000 µs.

### E-5: Setting off (covers FR-5, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "settings set multiroom off" "mode set airplay" "status"`
- **Expected**: no `ptp` lines; PSRAM use at least 512 KB lower than with it on.

## Edge case checks

### E-6: Leader lost (covers edge:leader)
- **Type**: human
- **Steps**:
  1. Switch off the leader during playback
- **Expected**: `airplay: group lost` after about 5 s, no crash.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-2, E-3 |
| FR-2 | E-1 |
| FR-3 | E-2, E-4 |
| FR-4 | E-3 |
| FR-5 | E-5 |
| NFR-1 | E-5 |
| edge:leader | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
