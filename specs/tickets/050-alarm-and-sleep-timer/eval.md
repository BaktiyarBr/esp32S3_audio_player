# 050: Alarm clock and sleep timer: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Sleep timer logic (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test with fake clock: 5 min timer, fade levels at 4:30, 4:45 and 5:00; end of track
- **Expected**: volume ramps linearly to zero over the last 30 s then pause; end-of-track stops at the track end.

### E-2: Sleep timer on board (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 90 "play /sdcard/test.flac" "sleep 1" "sleep"`
- **Expected**: `sleep: stops at` about one minute ahead, printed twice; about 60 s later `play: event paused`.

### E-3: Alarm logic (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host test with fake clock: alarm at 07:00 Mon-Fri, fire on Tuesday, snooze, stop, auto-stop at 60 minutes, two alarms same minute
- **Expected**: fires once; snooze fires again after 9 minutes; stop cancels; stops after 60 min; only one of two alarms fires.

### E-4: Alarm on board (covers FR-2, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "settings set tz UTC0" "wifi connect" "@wait 15" "time"`
  2. `firmware/aka_walkman/tools/hwlog.sh 240 "wifi connect" "@wait 15" "time" "alarm add $(date -u -d '+3 minutes' +%H:%M) mon,tue,wed,thu,fri,sat,sun /sdcard/test.flac 30"`
- **Expected**: `time:` shows `synced=1`; `alarm: fire` at the set minute, `play: start`, and `alarm: fade step=<n>` lines with rising n.

### E-5: Time not set (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "alarm add 07:00 mon /sdcard/test.flac 30"`
- **Expected**: `ERR time not set` when no NTP sync happened yet.

### E-6: Wake and sound (covers FR-4, FR-5)
- **Type**: human
- **Steps**:
  1. Set an alarm 3 minutes ahead, let the player go to sleep, wait
- **Expected**: it wakes, music fades in, a key snoozes it.

### E-7: Menu note (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show alarm" "lcd dump"`
- **Expected**: dump includes the text `needs power on`.

## Edge case checks

### E-8: Time zone (covers edge:tz)
- **Type**: automated
- **Steps**:
  1. Host test: `tz` set to `CET-1CEST,M3.5.0,M10.5.0/3`, alarm at 07:00 across the DST change
- **Expected**: fires at local 07:00 on both sides of the change.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3, E-4 |
| FR-3 | E-3 |
| FR-4 | E-5, E-6, E-7 |
| FR-5 | E-4, E-6 |
| edge:tz | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
