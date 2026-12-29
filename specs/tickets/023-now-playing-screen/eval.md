# 023: Now playing screen: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Text layout golden (covers FR-1, FR-4)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test/tag_vorbis.flac" "ui show now" "seek 92000" "lcd dump"`
  3. compare with `tests/golden/now_text.txt` (time digits may differ by 1 s)
- **Expected**: rows show `FLAC 16/44` (or the file's actual format), `Test Title`, `Test Artist`, a progress bar about 77 % filled (the file is 120 s long), `1:32` and the control row.

### E-2: Dense layout with cover (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test/tag_vorbis.flac" "ui show now" "ui key enc long" "lcd dump"`
- **Expected**: left 32×32 block is non-empty and its bit pattern equals the 128-byte cover bitmap from `tags` (checked with `tools/compare_cover.py`).

### E-3: Controls (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "play /sdcard/test.flac" "ui show now" "ui key enc push" "ui key mx3 press" "ui key enc rot +2" "lcd dump" "session"`
- **Expected**: playback paused by the push, the next-track log line after mx3, and the volume number in the dump increased.

### E-4: Badge logic (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test: format strings for flac 44100/16, flac 192000/24, dsd64, mp3, aac
- **Expected**: `FLAC 16/44`, `FLAC 24/192`, `DSD64`, `MP3`, `AAC`.

### E-5: Idle and long text (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 16 "ui show now" "lcd dump"`
- **Expected**: dump contains `No track` text pixels and no crash.

### E-6: Look (covers FR-1, FR-2)
- **Type**: human
- **Steps**:
  1. View both layouts while music plays
- **Expected**: matches the mockups in `docs/features.md` section 12; cover recognisable.

## Edge case checks

### E-7: Missing glyph (covers edge:glyph)
- **Type**: automated
- **Steps**:
  1. Host test: title `日本語`
- **Expected**: three box glyphs drawn, no crash.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-6 |
| FR-2 | E-2, E-6 |
| FR-3 | E-3 |
| FR-4 | E-1, E-4 |
| FR-5 | E-5 |
| edge:glyph | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
