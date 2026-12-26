# 049: Lyrics display (.lrc and embedded): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: LRC parsing (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host tests: multi-tag line, offset, UTF-16 BOM file, out-of-order tags, 200+ character line
- **Expected**: lines and times as expected; the long line truncated at 200; offsets applied.

### E-2: Screen at known times (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "seek 6000" "ui show lyrics" "lcd dump"`
- **Expected**: dump shows the lyric line scheduled at 6 s (from `tests/fixtures/lrc/test.lrc`) in the large font; previous and next lines in the small font.

### E-3: Follows seek (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "seek 2000" "seek 8000" "lyrics"`
- **Expected**: `lyrics: src=lrc lines=` followed by the right line for the new position after each seek.

### E-4: Unsynced and none (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test/flac_44100_16.flac" "lyrics" "ui show lyrics" "lcd dump"`
- **Expected**: `src=none` and the dump shows `No lyrics`.

### E-5: Embedded tags (covers FR-1, FR-4)
- **Type**: automated
- **Steps**:
  1. Host test: ID3 USLT and SYLT frames from the tag fixture generator (ticket 002 may add them; else the test builds them in memory)
- **Expected**: SYLT preferred over USLT over LRC.

### E-6: Toggle key (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "ui show now" "ui key enc long" "ui key enc long" "lcd dump"`
- **Expected**: the now-playing screen is shown again after the second toggle.

## Edge case checks

### E-7: Out of order (covers edge:order)
- **Type**: automated
- **Steps**:
  1. Host test: tags [00:10] then [00:05]
- **Expected**: sorted by time.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-5 |
| FR-2 | E-2, E-3 |
| FR-3 | E-4 |
| FR-4 | E-5, E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
