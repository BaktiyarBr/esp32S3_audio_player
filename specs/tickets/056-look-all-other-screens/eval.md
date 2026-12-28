# 056: All other screens in both looks: Evaluation

## Setup
All commands run from the project root.
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` exists).
3. Reference pictures come from the mock-up: `node design/lcd/render.js <tape|type> <screen> [row] [state JSON]` prints 48 rows of 84 characters, `#` dark and `.` clear, the format of `lcd dump`.
4. Board checks need the board on `/dev/ttyUSB0` and the ticket 002 fixture pack on its card. Run every board command through `firmware/aka_walkman/tools/hwlog.sh` (it takes the board lock). Exit 3 (`NO_BOARD`) means BLOCKED, not FAIL.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0, without compiler warnings in `main/` or `components/`, and the image fits the 6 MB app partition
- Host tests exit 0, with the new tests of this ticket: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build -j4 && ctest --test-dir $TMPDIR/host-build -j4 --output-on-failure`
- `firmware/aka_walkman/tools/format_check.sh` exits 0
- Host tests compare pictures with a small helper: at most 40 of the 4032 pixels may differ from the mock-up, unless a check says otherwise. A moved line or a wrong letter shows up; rounding does not.

## Acceptance checks

### E-1: Old text is gone (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `git grep -nE "aka_lcd_text\(" -- firmware/aka_walkman/components ":!*host_tests*" ":!*aka_lcd/*" ":!*aka_ui/*"`
- **Expected**: No line in a component of this ticket.

### E-2: Pictures (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host test in both looks: library row 2, queue row 0, stations row 1, lyrics, against for example `node design/lcd/render.js tape library 2` and `node design/lcd/render.js type lyrics 0 '{"t":3}'`
- **Expected**: Within the picture limit.

### E-3: Nothing lost (covers FR-2, FR-4)
- **Type**: automated
- **Steps**:
  1. Host tests: for each screen, the labels, values and texts handed to the kit; passkey 004217; alarm at 7:30
- **Expected**: All facts of the old screen; `004 217`; `7:30`.

### E-4: Behaviour (covers FR-5)
- **Type**: automated
- **Steps**:
  1. The existing host tests of all these components, changed only where they compare pictures or drawn text
- **Expected**: They pass.

### E-5: On the board (covers FR-1, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 45 "ui show library" "ui key enc push" "@wait 2" "ui show stations" "@wait 1" "ui show lyrics" "@wait 1" "ui show bluetooth" "@wait 1" "ui show alarm" "@wait 1" "ui show sleeptimer" "@wait 1" "ui show sysinfo" "@wait 1" "ui show update" "@wait 1" "ui show mpd" "@wait 1" "ui show dlna" "@wait 1" "lcd dump"`
- **Expected**: No crash, no `ui: slow draw`, no error line from `ui`.

## Edge case checks

### E-6: Empty, long, alarm (covers edge:empty, edge:long, edge:alarm)
- **Type**: automated
- **Steps**:
  1. Host test: empty library; a phone message of 200 letters; an alarm during a toast
- **Expected**: Notice `No music`; the last word comes into view; the alarm is on top.

## Regression checks
- Host tests of the untouched components still pass (same command)
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line
- `firmware/aka_walkman/tools/hwlog.sh 40 "play /sdcard/test.flac" "@wait 30" "session"`: the log shows `play: start` and `underruns=0`

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1, E-5 |
| FR-2 | E-2, E-3 |
| FR-3 | E-2 |
| FR-4 | E-3 |
| FR-5 | E-4, E-5 |
| edge:empty | E-6 |
| edge:long | E-6 |
| edge:alarm | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
