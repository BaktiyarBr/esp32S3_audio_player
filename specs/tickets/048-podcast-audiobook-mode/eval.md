# 048: Podcast and audiobook mode: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Position store (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: save, reload, changed size, finished flag at 29 s from the end
- **Expected**: resume 5 s earlier; mismatched size ignored; finished flagged.

### E-2: Resume on board (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "play /sdcard/Podcasts/test.flac" "seek 20000" "pause" "reboot"`
  2. `firmware/aka_walkman/tools/hwlog.sh 30 "play /sdcard/Podcasts/test.flac"`
- **Expected**: `play: start ... pos_ms=` between 14000 and 16000 (the test file is a copy of `test.flac` placed in `/sdcard/Podcasts`; check BLOCKED if it is missing).

### E-3: Time stretch quality (covers FR-2, NFR-1)
- **Type**: automated
- **Steps**:
  1. Host test: 1 kHz sine through the stretcher at 0.75, 1.5, 2.0; measure output length and the FFT peak; cycle count at 2.0 on 48 kHz
- **Expected**: length ratio within 1 % of 1/speed; peak at 1 kHz ±2 %; cost estimate below 35 % of a core (the board check below confirms).

### E-4: Speed on board (covers FR-2, FR-5, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "play /sdcard/Podcasts/test.flac" "speed 2.0" "speed"`
- **Expected**: `speed: 2.0`; `underruns=0`; core-1 load line `dsp: cpu_pct=` at most 35.

### E-5: Chapters (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host tests: M4B chapter track, MP3 CHAP frames, CUE
- **Expected**: chapter lists with correct start times; no chapters falls back to 15/30 s skips.

### E-6: Library view (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "ui show spoken" "lcd dump"`
- **Expected**: dump shows the item and a `[` progress bar.

### E-7: Listening (covers FR-2)
- **Type**: human
- **Steps**:
  1. Listen to speech at 1.5× and 2×
- **Expected**: intelligible, no warbling, no pitch change.

## Edge case checks

### E-8: Higher rate file (covers edge:rate)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "play /sdcard/test/flac_96000_24.flac" "speed 1.5"`
- **Expected**: `speed: unavailable`, playback normal.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3, E-4, E-7 |
| FR-3 | E-5 |
| FR-4 | E-6 |
| FR-5 | E-4 |
| NFR-1 | E-3, E-4 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
