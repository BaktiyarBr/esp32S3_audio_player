# 012: Ogg Vorbis, Opus and Matroska audio decoder: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Decode vorbis_44100.ogg (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd` (once)
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "decode /sdcard/test/vorbis_44100.ogg"`
  3. compare with: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test/vorbis_44100.ogg rms_dbfs
- **Expected**: `rms_l` and `rms_r` are within 0.5 dB of the manifest values; `frames` within 2112 of the manifest.

### E-2: Decode opus_48000.opus (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd` (once)
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "decode /sdcard/test/opus_48000.opus"`
  3. compare with: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test/opus_48000.opus rms_dbfs
- **Expected**: `rms_l` and `rms_r` are within 0.5 dB of the manifest values; `frames` within 2112 of the manifest.

### E-3: Decode speed (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "decode /sdcard/test/opus_48000.opus"`
- **Expected**: `decode_ms` is 5000 or less.

### E-4: Seek (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 45 "decode /sdcard/test/opus_48000.opus seek 220500"`
- **Expected**: log has `codec: seek req=220500 got=<g>` with |req-got| below 5000, then the normal summary line with no error.

### E-5: No leaks (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 45 "status" "decode /sdcard/test/opus_48000.opus" "status"`
- **Expected**: `heap_int_free` after the decode is within 2048 bytes of the value before it (no leak); `heap_psram_free` within 65536 bytes.

### E-6: MKA with FLAC (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "decode /sdcard/test/mka_flac.mka"`
  2. expected: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test/mka_flac.mka pcm_crc32_s32
- **Expected**: `crc32=` equals the manifest value. (Needs the FLAC decoder from ticket 009; if it is not merged yet the check is BLOCKED.)

## Edge case checks

### E-7: Registration and error path (covers FR-1, FR-5)
- **Type**: automated
- **Steps**:
  1. Host test with the decoder's parsing code: valid header, empty buffer, random bytes, header cut in half
- **Expected**: valid header recognised by extension and magic; the other three return an error code, no crash, no infinite loop (test finishes in under 2 s).

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-7 |
| FR-2 | E-1, E-2 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| FR-5 | E-7 |
| FR-6 | E-6 |
| NFR-1 | E-5 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
