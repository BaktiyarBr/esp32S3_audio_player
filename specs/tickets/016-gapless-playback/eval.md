# 016: Gapless playback: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Same-rate join is sample exact (covers FR-1, FR-4, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. Build with `CONFIG_AKA_AUDIO_TAP=y`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 40 "queue clear" "queue add /sdcard/test/gapless_a.flac" "queue add /sdcard/test/gapless_b.flac" "play-queue"`
  4. expected: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json - gapless_ab_pcm_crc32_s32
- **Expected**: after `play: queue end`, `audio: tap_crc32=` equals the manifest value and `frames=` equals 882000 (the combined frame count).

### E-2: Different-rate join (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "queue clear" "queue add /sdcard/test/gapless_b.flac" "queue add /sdcard/test/gapless_c_48k.flac" "play-queue"`
- **Expected**: `play: gap_ms=` followed by a number of 150 or less.

### E-3: Trimming (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests: MP3 with delay 576 padding 1152 and a 1000-frame decode; M4A edit list that skips 1105 frames
- **Expected**: output frame count equals total minus delay minus padding (MP3) and equals the edit-list duration (M4A).

### E-4: Gapless off (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "gapless off" "queue clear" "queue add /sdcard/test/gapless_a.flac" "queue add /sdcard/test/gapless_b.flac" "play-queue"`
- **Expected**: `play: gap_ms=` is greater than 0 between the two tracks.

### E-5: Listen for the join (covers FR-1)
- **Type**: human
- **Steps**:
  1. Play the gapless pair on headphones
- **Expected**: the 1 kHz tone continues across the join with no click or silence.

### E-6: No underruns (covers NFR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "queue clear" "queue add /sdcard/test/flac_192000_24.flac" "queue add /sdcard/test/flac_96000_24.flac" "play-queue"`
- **Expected**: all `underruns=` values are 0.

## Edge case checks

### E-7: Bad next and skip (covers edge:next)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "queue clear" "queue add /sdcard/test/gapless_a.flac" "queue add /sdcard/test/corrupt_truncated.flac" "queue add /sdcard/test.flac" "play-queue" "next" "status"`
- **Expected**: the corrupt entry logs `play: error`; later `play: start file=/sdcard/test.flac`; `heap_int_free` after is within 2048 bytes of before.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-5 |
| FR-2 | E-3 |
| FR-3 | E-2 |
| FR-4 | E-1 |
| FR-5 | E-4 |
| NFR-1 | E-1 |
| NFR-2 | E-6 |
| edge:next | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
