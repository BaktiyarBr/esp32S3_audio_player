# 051: Headphone detect, automatic gain and per-headphone EQ profiles: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Auto selection logic (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host test: 16, 31, 32, 150, 151, 600 Ω with volume at -10 dB; manual gain override; two profiles with ranges 8-31 and 200-400 Ω and a load of 250 Ω
- **Expected**: low, low, mid, mid, high, high, each set before unmute with volume at -30 dB; override wins; the second profile is selected.

### E-2: Measurement on the board (covers FR-1)
- **Type**: human
- **Steps**:
  1. Plug in low-impedance earphones, run `hp status`
  2. Plug in 250 Ω headphones, run `hp status`
- **Expected**: `present=1` both times, `gain=low` (or `mid` from 32 Ω) and `gain=high`.

### E-3: Plug and unplug while playing (covers FR-1, FR-2, FR-5)
- **Type**: human
- **Steps**:
  1. Play music, unplug, wait 2 s, plug in again, press play
  2. Start playback unplugged, then plug in
- **Expected**: first: playback pauses within 1 s and waits for play; second: a pause of about 4 s, toast with ohms and gain, then music at the safe level.

### E-4: Profile parsing (covers FR-3, FR-4)
- **Type**: automated
- **Steps**:
  1. Host tests: JSON profile, AutoEq ParametricEQ.txt with 10 filters, with 12 filters, malformed JSON
- **Expected**: 10 bands and preamp parsed; 12 filters truncated with a warning; malformed rejected with an error.

### E-5: Apply profile (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 40 "profile import /sdcard/test/autoeq_sample.txt" "profile use autoeq_sample" "eq"`
- **Expected**: `eq` shows the imported bands (the sample file is part of the fixture pack).

### E-6: Docs (covers FR-3)
- **Type**: automated
- **Steps**:
  1. `grep -c -E 'Filter|preamp|impedance' docs/profiles.md`
- **Expected**: at least 3.

### E-8: Plug event logic (covers FR-1, FR-5, FR-6)
- **Type**: automated
- **Steps**:
  1. Host test with a fake DAC: plug while idle, plug while playing, unplug while playing, unplug during measurement; a plug that shows present for 0.5 s, absent for 0.5 s, then present for good
- **Expected**: one measurement (two driver calls); pause-measure-resume in that order; pause and gain low; measurement dropped and state unplugged; for the bouncing plug no driver call until 1 s after the last change, then one measurement.

### E-9: Two readings must agree (covers FR-6)
- **Type**: automated
- **Steps**:
  1. Host test with a fake DAC returning these pairs: 22.5/22.2, 250/280, 250/300, 9/11, and 250 then invalid-response, each with previous gain `high`
- **Expected**: 22.2 Ω gain low; 250 Ω gain high; `hp: measure failed` with gain low and volume -30 dB; 9 Ω gain low without `measure failed`; `hp: measure failed` with gain low and volume -30 dB.

## Edge case checks

### E-7: Failed measure (covers edge:measure)
- **Type**: automated
- **Steps**:
  1. Host test: fake DAC returns invalid-response with previous gain `high`
- **Expected**: `hp: measure failed`, gain `low`, volume -30 dB.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-2, E-3, E-8 |
| FR-2 | E-1, E-3 |
| FR-3 | E-1, E-4, E-5, E-6 |
| FR-4 | E-4 |
| FR-5 | E-3, E-8 |
| FR-6 | E-8, E-9 |
| edge:measure | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
