# 006: Audio output engine (I2S, buffers, click-free switching): Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Tone at 44.1 kHz (covers FR-1, FR-6, NFR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "tone 1000 44100 16 10 both"`
- **Expected**: log has `audio: tone done frames=441000` (±1 %) and `underruns=0`.

### E-2: High-rate tone (covers FR-3, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 90 "tone 1000 192000 24 60 both" "status" "help" "@wait 65" "audio"`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 20 "tone 1000 352800 24 5 both"`
- **Expected**: first: `audio: tone done frames=` within 1 % of 11520000 and `underruns=0`; second: frames within 1 % of 1764000 and `underruns=0`.

### E-3: Rate switching (covers FR-3, FR-4, FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 25 "aswitch"`
- **Expected**: log has the three `audio: switch` lines for 44100->96000, 96000->192000, 192000->48000 (each `ok`).

### E-4: Buffer in PSRAM (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12`
- **Expected**: the log has `audio: ring_kb=4096 psram=1 feed core=1`.

### E-5: Channel and click quality (covers FR-4, FR-6)
- **Type**: human
- **Steps**:
  1. Headphones on; run `tone 1000 44100 16 5 l`, then `r`, then `aswitch`; then `tone 440 44100 16 3 both` three times
- **Expected**: left only, right only as commanded; no click, pop or noise at start, stop and rate switches.

### E-7: Underrun recovery (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test with a fake sink: starve the ring buffer for 100 ms then refill
- **Expected**: underrun counter is 1, a fade-in is applied (first 10 ms of samples ramp), no samples are repeated.

### E-8: Hooks, sink, taps (covers FR-7, FR-8, FR-9)
- **Type**: automated
- **Steps**:
  1. Host tests with a fake sink: a process function that inverts samples; two taps; the same function with `AKA_AUDIO_BITPERFECT`; switch the sink during playback; built-in CRC tap over a known 1000-frame buffer
- **Expected**: inverted samples reach the sink, and unchanged samples in bit-perfect mode; both taps see the same frames; after the switch only the new sink receives frames; the CRC equals the CRC-32 computed by the test.

### E-9: Locks, fault, shutdown (covers FR-10, FR-11, FR-12)
- **Type**: automated
- **Steps**:
  1. Host test with fake pm locks and a fake DAC clock: play, stop, clock loss for 200 ms, `aka_audio_restart()`, shutdown registry run
- **Expected**: locks are taken on play and released on stop; one `AKA_EVENT_AUDIO_FAULT` is posted; playback continues after restart; shutdown fades out and mutes.

## Edge case checks

### E-6: Invalid use (covers edge:invalid)
- **Type**: automated
- **Steps**:
  1. Host tests (with a fake I2S sink): write while closed, zero-length write, unsupported rate
- **Expected**: closed write returns invalid-state, zero-length returns OK, bad rate returns invalid-arg and state is unchanged.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-4 |
| FR-3 | E-2, E-3 |
| FR-4 | E-3, E-5 |
| FR-5 | E-7 |
| FR-6 | E-1, E-3, E-5 |
| FR-7 | E-8 |
| FR-8 | E-8 |
| FR-9 | E-8 |
| FR-10 | E-9 |
| FR-11 | E-9 |
| FR-12 | E-9 |
| NFR-1 | E-2 |
| NFR-2 | E-1 |
| edge:invalid | E-6 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
