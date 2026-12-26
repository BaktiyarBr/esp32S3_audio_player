# 007: Power hardware: KILL line, charger and fuel gauge: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Battery readout (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12 "batt"`
- **Expected**: line `power: soc=` with a value 0..100 (or `fuel gauge missing`), `mv=` between 3000 and 4300, `rate=` and `state=` present.

### E-2: Charge state logic (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test feeds (soc, rate) reads: (50,+5),(50,+5); (99,0); (50,-8); no ACK
- **Expected**: states are `charging` only after the second read, then `full`, `discharging`, `unknown`; one event per change.

### E-3: Dry-run shutdown (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "power off dry"`
- **Expected**: log has `power: shutdown sequence done (dry)`, `OK`, and the board stays running (a following `status` still answers).

### E-4: Power key (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test with a fake pin and clock: pin low at boot then released; press 200 ms; press 3000 ms
- **Expected**: no event for the boot press; DOWN and UP with 200 ms; at 3000 ms `aka_power_off(false)` is called once (fake KILL).

### E-5: Real power off (covers FR-2)
- **Type**: human
- **Steps**:
  1. Run `power off` with only the battery connected
- **Expected**: board powers off completely (no LED, no serial output); power key turns it on again.

### E-6: Battery thresholds (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test of the threshold logic: feed soc 12, 10, 9, 3, 2, 5, 6, 11
- **Expected**: LOW fires once at the first 10, CRITICAL once at 3, no repeats until soc rises above 12 / 5 respectively.

### E-7: Command list and bus time (covers FR-6, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12 "help" "batt"`
- **Expected**: help lists `batt` and `power off`; `batt` finishes with `OK`; code review confirms the I2C lock is held under 5 ms.

### E-9: Power key and charging on the board (covers FR-1, FR-4)
- **Type**: human
- **Steps**:
  1. Press the knob briefly, then hold it for 3 s
  2. Switch on again, plug a charger into the battery port, wait 2 minutes, run `batt`
- **Expected**: the first press only logs; the hold powers off; `state=charging`.

## Edge case checks

### E-8: Missing fuel gauge (covers edge:nogauge)
- **Type**: automated
- **Steps**:
  1. Host test with fake I2C returning no ACK
- **Expected**: returns soc=-1, logs `fuel gauge missing`, posts no battery events.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-4, E-9 |
| FR-2 | E-3, E-5 |
| FR-3 | E-1 |
| FR-4 | E-2, E-9 |
| FR-5 | E-6 |
| FR-6 | E-7 |
| NFR-1 | E-7 |
| edge:nogauge | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
