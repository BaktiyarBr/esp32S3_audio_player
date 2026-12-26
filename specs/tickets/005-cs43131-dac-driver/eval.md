# 005: CS43131 DAC driver: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Init and ID (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12 "dac id"`
- **Expected**: log has `cs43131: id=0x` and `OK`; no `init failed`.

### E-2: Format switching (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "dac fmt 44100 16" "dac fmt 48000 24" "dac fmt 96000 24" "dac fmt 192000 24" "dac fmt 12345 16"`
- **Expected**: four `cs43131: format rate=` lines with `clk=pll` for 44100 and `clk=xtal` for 48000/96000/192000; the last command prints `ERR` and the previous format stays.

### E-3: Volume and mute (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "dac vol -20" "dac vol -200" "dac mute 1" "dac regs"`
- **Expected**: `dac vol -200` logs a clamp warning and ends `OK`; after `dac mute 1`, `dac regs` shows the mute bit set (the worker documents which register and bit in the component header).

### E-4: Power down and re-init (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 16 "dac off" "dac id" "dac on" "dac id"`
- **Expected**: after `dac off` the id read reports `ERR` (DAC off); after `dac on` the id is read again with the same `id=0x`.

### E-5: Console commands exist (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 10 "help"`
- **Expected**: help lists `dac id`, `dac vol`, `dac mute`, `dac gain`, `dac regs`.

### E-6: Init time and sound (covers NFR-1)
- **Type**: human
- **Steps**:
  1. Plug headphones in, power-cycle, listen at the moment of boot
- **Expected**: no click or pop at boot; init time below 500 ms from log timestamps.

### E-8: DoP switch and shutdown (covers FR-6, FR-7)
- **Type**: automated
- **Steps**:
  1. Host test with a fake I2C bus: `set_dop(true)`, `set_dop(false)`, shutdown registry run
- **Expected**: mute is written before and unmute after each DoP switch; shutdown ends with reset asserted and the 1.8 V rail off.

### E-9: Detect and load logic (covers FR-3, FR-8, FR-9)
- **Type**: automated
- **Steps**:
  1. Host test with a fake I2C bus: init; status `0x40`, `0x20` and `0x00`; each gain profile; load measurement with 33/31 Ω, while playing, unplugged, with the out-of-range flag set, and with 0.5/5.0 Ω and no error flag
- **Expected**: 0xD0000 is written with 0xEA; present is 1, 0, 0; OUT_FS is 00, 01, 10 and HV mode is never set; results are 31 Ω, invalid-state, not-found, invalid-response, invalid-response; the measurement block is off after every case.

### E-10: Detect and load on the board (covers FR-8, FR-9)
- **Type**: human
- **Steps**:
  1. Unplugged: run `dac hp`
  2. Plug in headphones of known impedance: run `dac hp`, then `dac load`
- **Expected**: first `present=0`; then `present=1` and both values within ±15 % of the DC resistance measured with a multimeter (it can differ from the printed nominal impedance).

## Edge case checks

### E-7: No DAC (covers edge:noack)
- **Type**: human
- **Steps**:
  1. Hold DAC_RST low with a jumper or use a board with no DAC and boot
- **Expected**: `cs43131: init failed (no ack)` and `aka_walkman: boot ok` still appears.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2 |
| FR-3 | E-3, E-9 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-8 |
| FR-7 | E-8 |
| FR-8 | E-9, E-10 |
| FR-9 | E-9, E-10 |
| NFR-1 | E-6 |
| edge:noack | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-10 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
