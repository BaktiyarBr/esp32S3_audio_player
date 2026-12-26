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

### E-1: Auto selection logic (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: 16, 32, 150, 151, 600 Ω; manual override; missing measure
- **Expected**: low, mid, mid, high, high; override wins; missing keeps current.

### E-2: Measurement on board (covers FR-1)
- **Type**: human
- **Steps**:
  1. Plug in 32 Ω earphones and 250 Ω headphones in turn, run `hp status`
- **Expected**: impedance within ±30 % of the nominal values; `present=1`.

### E-3: Swap headphones (covers FR-2, FR-5)
- **Type**: human
- **Steps**:
  1. Stop, swap IEMs for 250 Ω headphones, press play
  2. Stop, unplug, press play
- **Expected**: first: toast with profile `high` and volume at the safe level; second: toast `No headphones?`.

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

## Edge case checks

### E-7: Failed measure (covers edge:measure)
- **Type**: automated
- **Steps**:
  1. Host test: fake DAC returns an invalid reading
- **Expected**: `hp: measure failed`, gain unchanged.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-2 |
| FR-2 | E-1, E-3 |
| FR-3 | E-4, E-5, E-6 |
| FR-4 | E-4 |
| FR-5 | E-3 |
| edge:measure | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
