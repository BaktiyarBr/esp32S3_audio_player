# 021: Input: encoder, keys and buttons: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Decoder logic (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host tests feed encoder pin sequences: 20 clean clockwise steps, 20 counterclockwise, bounce at each step, 30 steps/s burst
- **Expected**: 20/-20 steps counted exactly; bounce adds none; acceleration factor 2 at 10 steps/s and 4 at 20.

### E-2: Event timing logic (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host tests with a fake clock: MX1 press 100 ms, press 800 ms, two presses 200 ms apart, hold 2 s; encoder push of 200 ms, 1000 ms and 3100 ms via fake power-key events
- **Expected**: press/release, press/long/release, press/double, repeat from 500 ms every 150 ms; encoder gives `push`, `long`, and no event.

### E-3: Injected events on board (covers FR-2, FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "input log on" "input inject mx1 press" "input inject mx1 release" "input inject enc rot +3"`
- **Expected**: log has `input: key=mx1 evt=press`, `evt=release` and `input: key=enc evt=rot val=3`.

### E-4: Key map (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test reads `key_map.h` table
- **Expected**: MX1..MX4, tactile button and encoder entries match the default map in the requirement.

### E-5: Lock (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 16 "input log on" "input inject mx4 long" "input inject mx1 press" "input inject mx4 long" "input inject mx1 press"`
- **Expected**: `input: lock=1`, then no delivery of the first mx1 press (`dropped` line), then `input: lock=0` and the second press delivered.

### E-6: Real keys (covers FR-1, FR-2, FR-3)
- **Type**: human
- **Steps**:
  1. Press each key and the knob, turn the knob fast and slow, with `input log on`
- **Expected**: every physical control produces the matching log line; no missed or doubled steps; fast turning accelerates.

### E-7: Latency (covers NFR-1)
- **Type**: automated
- **Steps**:
  1. Host test with fake GPIO, fake ADC and timestamps: pin change to event post
- **Expected**: at most 15 ms including debounce.

## Edge case checks

### E-8: Ladder decoding and chords (covers FR-1, edge:chord)
- **Type**: automated
- **Steps**:
  1. Host test feeds ADC fractions 1.0, 0.64, 0.52, 0.41, plus ±0.03 noise, and one single-sample spike
- **Expected**: none, second key, first key, both keys are decoded in every noisy case; the spike produces no event.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-6, E-8 |
| FR-2 | E-2, E-3, E-6 |
| FR-3 | E-4, E-6 |
| FR-4 | E-5 |
| FR-5 | E-3 |
| NFR-1 | E-7 |
| edge:chord | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-8 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
