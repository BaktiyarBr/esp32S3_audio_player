# 014: DSD (DSF/DFF) playback via DoP: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: DSF DoP stream (covers FR-1, FR-2, FR-3, FR-4)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "dsd /sdcard/test/dsd64.dsf"`
  3. `python3 firmware/aka_walkman/tools/dop_crc.py $TMPDIR/sd/test/dsd64.dsf`
- **Expected**: log has `dsd: dop rate=176400 channels=2 marker_ok=1`, `dsd: crc32_first100k=` equal to dop_crc.py output, `dsd: done` with `underruns=0`.

### E-2: DFF DoP stream (covers FR-1, FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "dsd /sdcard/test/dsd64.dff"`
  2. `python3 firmware/aka_walkman/tools/dop_crc.py $TMPDIR/sd/test/dsd64.dff`
- **Expected**: `crc32_first100k` equals dop_crc.py output; `underruns=0`.

### E-3: Host parser tests (covers FR-1, FR-2, FR-6)
- **Type**: automated
- **Steps**:
  1. Host tests: parse the generated DSF and DFF, pack 1000 DoP words, parse a DSD256 header and a DST DFF header
- **Expected**: rates and channels correct; marker bytes alternate 0x05/0xFA; DSD256 and DST rejected with the named errors.

### E-4: Transition quiet (covers FR-5)
- **Type**: human
- **Steps**:
  1. Headphones on: play `dsd /sdcard/test/dsd64.dsf` (a 1 kHz tone is audible), then `tone 1000 44100 16 5 both`, then the DSD file again
- **Expected**: 1 kHz tone audible in DSD; no loud pop at PCM↔DSD switches.

### E-5: Underruns (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "dsd /sdcard/test/dsd64.dsf"`
- **Expected**: `underruns=0`.

### E-7: DSD128 (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "dsd /sdcard/test/dsd128.dsf"`
  2. `python3 firmware/aka_walkman/tools/dop_crc.py $TMPDIR/sd/test/dsd128.dsf`
- **Expected**: `dsd: dop rate=352800 channels=2 marker_ok=1`, CRC equal to dop_crc.py output, `underruns=0`.

## Edge case checks

### E-6: Bad DSD input (covers edge:bad)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "dsd /sdcard/test/corrupt_truncated.flac" "dsd /sdcard/nosuch.dsf"`
- **Expected**: `ERR` lines (`unsupported`/`not found`), board stays up.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2, E-3, E-7 |
| FR-2 | E-1, E-3, E-7 |
| FR-3 | E-1 |
| FR-4 | E-1, E-2 |
| FR-5 | E-4 |
| FR-6 | E-3 |
| NFR-1 | E-5 |
| edge:bad | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
