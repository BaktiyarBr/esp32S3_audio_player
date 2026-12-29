# 008: Decoder framework with WAV and AIFF: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: WAV decode bit-exact (covers FR-3, FR-5)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "decode /sdcard/test/wav_44100_16.wav" "decode /sdcard/test/wav_96000_24.wav" "decode /sdcard/test/wav_192000_24.wav"`
  3. expected: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test/wav_96000_24.wav pcm_crc32_s32
- **Expected**: each `decode` prints its `crc32=` equal to the manifest value; three `OK` lines.

### E-2: AIFF decode bit-exact (covers FR-4, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "decode /sdcard/test/aiff_44100_16.aiff"`
  2. expected: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test/aiff_44100_16.aiff pcm_crc32_s32
- **Expected**: `crc32=` equals the manifest.

### E-3: Registry and probe (covers FR-1, FR-2, FR-6)
- **Type**: automated
- **Steps**:
  1. Host tests: register a fake decoder in the test and open `x.fake`; open a WAV renamed to `.bin`; open a file with unknown magic; open the same WAV through a non-seekable source with hint `audio/wav`
- **Expected**: fake decoder opens; renamed WAV opens with `ext mismatch`; unknown returns unsupported; the non-seekable source gives the same samples as the file.

### E-4: Speed (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "decode /sdcard/test/wav_192000_24.wav"`
- **Expected**: `decode_ms` below 1000 for the 10 s file.

## Edge case checks

### E-5: Error cases (covers edge:errors)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "decode /sdcard/test/empty.mp3" "decode /sdcard/nosuchfile.wav"`
- **Expected**: `ERR` lines for both (`unsupported`/`truncated` and `not found`), board keeps running.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-3 |
| FR-2 | E-3 |
| FR-3 | E-1 |
| FR-4 | E-2 |
| FR-5 | E-1, E-2 |
| FR-6 | E-3 |
| NFR-1 | E-4 |
| edge:errors | E-5 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-5 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
