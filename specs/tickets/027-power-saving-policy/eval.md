# 027: Power saving and low-battery policy: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Idle transitions (covers FR-1, FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 130 "settings set backlight_timeout 5" "pm status"`
- **Expected**: within 2 minutes the log shows state changes active, dim, display_off, idle_sleep with the DAC power-down line `cs43131: power down`.

### E-2: CPU scaling (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 80 "play /sdcard/test.flac" "pm status" "stop" "play /sdcard/test/flac_192000_24_long.flac" "@wait 2" "pm status"`
- **Expected**: `cpu_mhz=160` during the first and `cpu_mhz=240` during the second; `underruns=0`.

### E-3: Resume from sleep (covers FR-3, NFR-1)
- **Type**: human
- **Steps**:
  1. Pause, wait 90 s, press MX1
  2. Pause, wait 90 s, turn the encoder
- **Expected**: both wake the player; audio starts within 700 ms of the MX1 press (200 ms sampling plus 500 ms), no pop, volume unchanged.

### E-4: Auto-off (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_PM_DRYRUN=y`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 90 "settings set autooff 1" "play /sdcard/test.flac" "pause"`
- **Expected**: about 60 s after `pause` the log has `power: shutdown sequence done (dry)`.

### E-5: Battery policy logic (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test: events LOW, then CRITICAL, then charging=1 during the countdown
- **Expected**: volume limit 80 % set once; countdown starts at CRITICAL; cancelled by charging.

### E-6: Status command (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "pm status"`
- **Expected**: line `pm: state=active cpu_mhz=` plus lock counts.

## Edge case checks

### E-7: Race on wake (covers edge:wake)
- **Type**: automated
- **Steps**:
  1. Host test: key event during the display_off to idle_sleep transition
- **Expected**: transition cancelled, state returns to active.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2 |
| FR-3 | E-1, E-3 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-6 |
| NFR-1 | E-3 |
| edge:wake | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
