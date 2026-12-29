# 055: Now playing, visualizer and system pictures in both looks: Evaluation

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

### E-1: Now playing pictures (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: tracks 0, 2 and 3 of `design/lcd/data.js`, playing, paused and locked, bands at 100 %, for example against `node design/lcd/render.js tape now 0 '{"track":3,"pos":60,"locked":true}'` and `node design/lcd/render.js type now 0 '{"track":2,"pos":120}'`
- **Expected**: Within the picture limit; 80 for Cassette, because of the reels.

### E-2: Card and volume (covers FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "settings set look 0" "play /sdcard/test/tag_vorbis.flac" "ui show now" "ui key enc long" "@wait 1" "lcd dump" "ui key enc long" "@wait 1" "ui key enc rot +2" "lcd dump" "@wait 3" "lcd dump"`, then `compare_cover.py` on the first dump
- **Expected**: Cover correct; then the fader; then the cassette again.

### E-3: Movement (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test with the fake clock: 2 s playing with and without may-move, and paused
- **Expected**: About 30 pictures; at most 3; at most 6 (the times blink).

### E-4: Load (covers NFR-1, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh 80 "settings set motion 1" "settings set look 1" "repeat one" "play /sdcard/test/flac_96000_24.flac" "ui show now" "@wait 25" "settings set look 0" "@wait 15" "ui show vu" "@wait 15" "session" "settings set motion 0" "repeat off"`
- **Expected**: `underruns=0`, no `ui: slow draw`.

### E-5: System pictures (covers FR-6)
- **Type**: automated
- **Steps**:
  1. Host test in both looks: splash, charging, progress, `E01`, battery warning; sources with one that is not built in
- **Expected**: Each text is there; `On`, `Off`, `N/A`; the existing tests for opening and closing pass.

### E-6: Look (covers FR-1, FR-5)
- **Type**: human
- **Steps**:
  1. Play music in both looks
- **Expected**: Reels turn visibly, the title stays readable. If letters smear, note it: the speed can be lowered.

### E-8: Tables (covers FR-7)
- **Type**: automated
- **Steps**:
  1. `git grep -nE "\b(sin|cos|sqrt)f?\(" -- firmware/aka_walkman/components/screens/aka_screen_now_playing firmware/aka_walkman/components/screens/aka_screen_extra ":!*host_tests*" ":!*aka_extra_meter.c"` (that file only fills the tables of the audio analysis, once)
  2. Host test in Cassette: `now` with the reels at 8 angles spread over a full turn and the tape at 0, 50 and 100 %, and `meter` with levels 0, 50 and 100 %, against the mock-up code
- **Expected**: No line; within 80 pixels.

## Edge case checks

### E-7: Missing data (covers edge:radio, edge:tags, edge:idle, edge:hours)
- **Type**: automated
- **Steps**:
  1. Host test: length 0; no tags, no cover; stopped; position 3723 s
- **Expected**: `LIVE`; file name and icon; `No track`; `1:02:03`.

## Regression checks
- Host tests of the untouched components still pass (same command)
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line
- `firmware/aka_walkman/tools/hwlog.sh 40 "play /sdcard/test.flac" "@wait 30" "session"`: the log shows `play: start` and `underruns=0`

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1, E-6 |
| FR-2 | E-2 |
| FR-3 | E-2 |
| FR-4 | E-3 |
| FR-5 | E-4, E-6 |
| FR-6 | E-5 |
| FR-7 | E-8 |
| NFR-1 | E-4 |
| edge:radio | E-7 |
| edge:tags | E-7 |
| edge:idle | E-7 |
| edge:hours | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
