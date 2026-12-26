# 019: DSP: volume curve, ReplayGain and parametric EQ: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Volume curve (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: for n in 0..100 compute dB; check monotonic and step limits
- **Expected**: curve is monotonic; step size at most 1 dB for n >= 80 and at most 3 dB for n < 20; vol 100 = 0 dB; vol 0 = -80 dB.

### E-2: Volume on board (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "vol 30" "vol 100" "vol 0" "dac regs"`
- **Expected**: `dsp: vol=30 db=` about -30; the DAC volume register changes between the commands.

### E-3: ReplayGain maths (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: gain -8 dB, peak 0.5 and gain +6 dB, peak 0.9, preamp +2
- **Expected**: first applies -8 dB; second reports limited and the output peak is at most 1.0.

### E-4: EQ filter response (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test: 1 kHz peaking +6 dB Q 1 at 44.1 kHz; run a 1 kHz sine and a 100 Hz sine through it
- **Expected**: 1 kHz amplitude rises by 6 dB ±0.2 dB; 100 Hz changes by less than 0.5 dB.

### E-5: Bypass is bit-exact (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/make_fixtures.py --out $TMPDIR/sd`
  2. Build with `CONFIG_AKA_AUDIO_TAP=y`
  3. `firmware/aka_walkman/tools/hwlog.sh -f 30 "eq off" "play /sdcard/test.flac" "stop"`
  4. expected: python3 firmware/aka_walkman/tools/manifest_get.py $TMPDIR/sd/manifest.json test.flac pcm_crc32_s32
- **Expected**: `audio: tap_crc32` for the played part equals the CRC of the same frames from the manifest when playing the whole file (play it to the end for this check); with `eq preset Flat` the value is identical.

### E-6: Rate change recompute (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test: coefficients for 44100 vs 96000 give the same gain at the centre frequency
- **Expected**: gain at centre frequency is within 0.1 dB for both rates.

### E-7: EQ CPU cost (covers FR-6, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 80 "eq preset Warm" "play /sdcard/test/flac_192000_24.flac" "dsp stats"`
- **Expected**: `dsp: cpu_pct=` at most 40; `underruns=0`.

### E-8: Smooth changes and listening (covers NFR-2)
- **Type**: human
- **Steps**:
  1. Play music and move the volume and EQ gains while listening
- **Expected**: no clicks or zipper noise during changes.

## Edge case checks

### E-9: Missing tags (covers edge:tags)
- **Type**: automated
- **Steps**:
  1. Host test: ReplayGain mode track with no tag
- **Expected**: gain 0 dB, no error.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3 |
| FR-3 | E-4 |
| FR-4 | E-5 |
| FR-5 | E-6 |
| FR-6 | E-7 |
| NFR-1 | E-7 |
| NFR-2 | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
