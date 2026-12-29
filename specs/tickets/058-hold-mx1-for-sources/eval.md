# 058: Hold MX1 for the source picker, SW5 no longer used: Evaluation

## Setup
All commands run from the project root.
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` exists).
3. Board checks need the board on `/dev/ttyUSB0` and `/sdcard/test.flac` on its card. Run every board command through `firmware/aka_walkman/tools/hwlog.sh` (it takes the board lock; `-f` flashes first). Exit 3 (`NO_BOARD`) means BLOCKED, not FAIL.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0, without compiler warnings in `main/` or `components/`
- Host tests exit 0, with the new tests of this ticket: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build -j4 && ctest --test-dir $TMPDIR/host-build -j4 --output-on-failure`
- `firmware/aka_walkman/tools/format_check.sh` exits 0

## Acceptance checks

### E-1: Holding opens the picker (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test in `aka_screen_extra/host_tests/test_screens.c`, in place of `src_key_opens_the_source_picker`: send `AKA_EVENT_KEY` with MX1 press, then long
  2. The same with MX1 press, then release
- **Expected**: 1: the top screen is `sources` after the long event, before any release. 2: the top screen is still `home`.

### E-2: Play/pause on release (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host tests in `aka_screen_now_playing/host_tests/test_screen.c`, counting the session commands on now playing: (a) MX1 press; (b) then release; (c) press, long, release; (d) release alone, just after the screen opened; (e) press, leave the screen, come back, release
- **Expected**: (a) 0 commands; (b) exactly 1 `AKA_SESSION_CMD_PLAY_PAUSE`; (c), (d), (e) 0 commands.

### E-3: SW5 is gone from the code (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `git grep -nE "AKA_KEY_SRC|AKA_ACTION_SOURCE_PICKER|tactile" -- firmware/aka_walkman/components firmware/aka_walkman/main`
  2. `git grep -n "PIN_BOOT_KEY" -- firmware/aka_walkman/components firmware/aka_walkman/main`
- **Expected**: 1: no line, except a comment in `board_pins.h` that says SW5 is only for flashing. 2: exactly two lines: the define in `board_pins.h` and the entry in `KEPT_PINS` of `aka_pm_sleep.c`.

### E-4: The name `src` is refused (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test in `aka_input/host_tests/test_console.c`: `input inject src press` is in the list of refused commands
  2. `git grep -n "mx4|src" -- firmware/aka_walkman/components`
- **Expected**: 1: the command fails and posts no event. 2: no line.

### E-5: Texts (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `git grep -nwE "SRC" -- firmware/aka_walkman/components/aka_usb_msc firmware/aka_walkman/components/aka_usb_audio firmware/aka_walkman/components/screens`
  2. `git grep -niE "Hold pause" -- firmware/aka_walkman/components/aka_usb_msc firmware/aka_walkman/components/aka_usb_audio`
  3. `git grep -nE '"[^"]*MX[1-4][^"]*"' -- firmware/aka_walkman/components ":!*host_tests*"`
- **Expected**: 1: no line. 2: `aka_msc_screen.c` has it for both the waiting and the connected text, `aka_uac_screen.c` once. 3: only log messages (`ESP_LOG`) and code comments, no text for the display.

### E-6: Docs (covers FR-7)
- **Type**: CLI
- **Steps**:
  1. `grep -nE "SW5|MX1|tactile" docs/features.md README.md`
- **Expected**: Section 6 of `docs/features.md` says that holding play/pause opens the source picker, and SW5 is named only for flashing. `README.md` still has `hold BOOT (SW5), press reset (SW6), release BOOT`, and does not count the tactile buttons as controls.

### E-7: On the board (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "@wait 3" "session" "input inject mx1 press" "input inject mx1 long" "input inject mx1 release" "@wait 1" "session" "lcd dump" "ui back" "@wait 1" "input inject mx1 press" "input inject mx1 release" "@wait 1" "session"`
- **Expected**: The log shows `screen=sources` once. The first two `session:` lines have the same `state=`; the third has another.

### E-8: Leaving USB storage (covers FR-1, FR-6)
- **Type**: human
- **Steps**:
  1. Menu > USB storage > knob push. Read the screen, then hold play/pause (bottom left) for a second and choose Local SD
  2. The same with a computer connected
- **Expected**: The text says `Hold pause` and is not cut off, in both looks; Sources opens; after Local SD the library is back.

### E-9: Sleep and flashing (covers FR-5)
- **Type**: human
- **Steps**:
  1. Pause and wait until the player sleeps. Press SW5. Then press play/pause
  2. Hold SW5, tap SW6, release SW5, and flash
- **Expected**: SW5 does nothing; play/pause wakes the player. Flashing works.

## Edge case checks

### E-10: Lock, twice, animation (covers edge:lock, edge:twice, edge:animation)
- **Type**: automated
- **Steps**:
  1. `aka_input/host_tests/test_lock.c`: MX1 held 800 ms while locked
  2. `aka_screen_extra` host test: MX1 press, long, release, press, long, release, then MX4 press, release
  3. `aka_screen_animation` host test, in place of `test_src_ends_on_about_despite_the_source_picker`: MX1 press, with `sources` opened by the long event, then MX4 press, release
- **Expected**: 1: only `AKA_EVENT_LOCKED_KEY` events, no `AKA_EVENT_KEY`. 2: `sources` after both holds, `home` after MX4. 3: `settings_about`.

## Regression checks
- The existing host tests of MX2, MX3, MX4 and the knob pass without changes (same command)
- `python3 firmware/aka_walkman/tools/check_pins.py firmware/aka_walkman/main/board_pins.h` exits 0
- `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|---|---|
| FR-1 | E-1, E-7, E-8 |
| FR-2 | E-2, E-7 |
| FR-3 | E-2 |
| FR-4 | E-3, E-4 |
| FR-5 | E-3, E-9 |
| FR-6 | E-5, E-8 |
| FR-7 | E-6 |
| edge:lock | E-10 |
| edge:twice | E-10 |
| edge:animation | E-10 |

## Definition of done
- [ ] All automated checks pass
- [ ] All checks E-1…E-10 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
