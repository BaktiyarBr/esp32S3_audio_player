# 017: Tags and cover art: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: ID3 tags (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/tag_id3.mp3"`
- **Expected**: `tags: title=Test Title artist=Test Artist album=Test Album track=3/9`.

### E-2: Vorbis comments (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/tag_vorbis.flac"`
- **Expected**: same four values as above.

### E-3: MP4 atoms (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/tag_mp4.m4a"`
- **Expected**: same four values.

### E-4: Cover bitmap matches reference (covers FR-3, FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/tag_vorbis.flac"`
  2. `python3 firmware/aka_walkman/tools/dither_ref.py $TMPDIR/sd/test/tag_cover_ref.jpg`
- **Expected**: `cover: src=embedded 32x32 crc32=` equals the CRC printed by dither_ref.py.

### E-5: Folder cover and none (covers FR-3, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/flac_44100_16.flac"`
- **Expected**: either `cover: none` (no cover in the folder) or `cover: src=folder`, never a crash.

### E-6: Encoding tests (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests: ID3v2.3 UTF-16 with BOM, ID3v2.4 UTF-8, ISO-8859-1 with `é`, 200-byte title
- **Expected**: all converted to correct UTF-8; the 200-byte title is cut at 127 bytes on a character boundary.

### E-7: Timing (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tags /sdcard/test/tag_mp4.m4a"`
- **Expected**: the code logs `tags: ms=<n>` with n below 100 (cover decode time logged separately, below 600 for the 300×300 test cover).

## Edge case checks

### E-8: Corrupt and huge (covers edge:corrupt)
- **Type**: automated
- **Steps**:
  1. Host tests: ID3 frame size beyond the tag, FLAC PICTURE with length 9 MB; a progressive JPEG header of 2000×2000
- **Expected**: first returns parsed fields and `warn corrupt`; second and third `cover: too large`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2, E-3 |
| FR-2 | E-1, E-6 |
| FR-3 | E-4, E-5 |
| FR-4 | E-4 |
| FR-5 | E-4, E-5 |
| NFR-1 | E-7 |
| edge:corrupt | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
