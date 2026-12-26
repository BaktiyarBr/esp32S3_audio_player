# 026: Extra screens: splash, VU meter, source picker, warnings: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Splash (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10`
- **Expected**: log has `ui: splash shown` and `boot ok` within 3 s of reset.

### E-2: Spectrum math (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: 1 kHz sine at 44.1 kHz through the 12-band mapper; silence; peak hold decay
- **Expected**: energy lands in the band containing 1 kHz; silence gives zeros; peak falls 1 px per 60 ms.

### E-3: Spectrum on board (covers FR-2, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "ui show spectrum" "@wait 2" "lcd dump"`
- **Expected**: dump shows two tall bars near the 1 kHz and 1.5 kHz bands; `underruns=0`.

### E-4: Source picker (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show sources" "lcd dump"`
- **Expected**: dump has the `Local SD` row; sources not built in are absent or greyed.

### E-5: Battery and charge screens (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui event batt_low" "lcd dump" "ui event batt_critical" "lcd dump"`
- **Expected**: first dump shows the `LOW BATTERY` toast; second shows the full-screen warning.

### E-6: Progress and errors (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui progress 40 Updating" "lcd dump" "ui error E01" "lcd dump" "ui error E99" "lcd dump"`
- **Expected**: progress bar about 40 % filled with `Updating`; `E01 NO SD`; third shows `E??`.

### E-7: Lock overlay (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "input inject mx4 long" "input inject mx1 press" "lcd dump"`
- **Expected**: dump shows `LOCKED`.

### E-8: Look (covers FR-2, FR-4)
- **Type**: human
- **Steps**:
  1. Watch splash, spectrum and charging screens
- **Expected**: animations smooth and legible.

## Edge case checks

### E-9: Silence (covers edge:silent)
- **Type**: automated
- **Steps**:
  1. Host test: all-zero buffer
- **Expected**: no NaN, bars at zero.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2, E-3, E-8 |
| FR-3 | E-4 |
| FR-4 | E-5, E-8 |
| FR-5 | E-6 |
| FR-6 | E-7 |
| NFR-1 | E-3 |
| edge:silent | E-9 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
