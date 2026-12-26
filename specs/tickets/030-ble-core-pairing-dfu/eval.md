# 030: BLE core, pairing manager and BLE DFU: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Memory on/off (covers FR-1, NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "status" "ble on" "status" "ble off" "status"`
- **Expected**: advertising line after `ble on`; `heap_int_free` drops by at most 92160 bytes with the stack on and returns to within 5120 bytes after `ble off`.

### E-2: Bond logic (covers FR-2, FR-3)
- **Type**: automated
- **Steps**:
  1. Host test: add 9 bonds, forget one, forget all; directed advertising timer
- **Expected**: 8 bonds kept (oldest dropped), forget works, 10 s directed then undirected.

### E-3: Pair a phone (covers FR-2)
- **Type**: human
- **Steps**:
  1. Pair the phone with `aka_walkman`, compare the passkey on the LCD
- **Expected**: pairing completes, `ble list` shows the bond; unpair and a wrong passkey fail with `pairing failed`.

### E-4: DFU protocol (covers FR-4)
- **Type**: automated
- **Steps**:
  1. Host test of the chunk protocol: 1 MB in 240-byte chunks, drop chunk 100, corrupt the CRC of 200, disconnect at 50 % and resume
- **Expected**: image reassembled equals the source; resend requested for 100 and 200; resume starts at the last good offset.

### E-5: DFU on board (covers FR-4, FR-6)
- **Type**: human
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/ble_dfu.py <address> aka_walkman.bin aka_walkman.sig`
- **Expected**: progress shown on the LCD, `ota: update ok`, new version after reboot.

### E-6: Settings screens (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show bluetooth" "lcd dump"`
- **Expected**: dump shows `Bluetooth` and the on/off item.

## Edge case checks

### E-7: Interrupted DFU (covers edge:dfu)
- **Type**: automated
- **Steps**:
  1. Host test: disconnect and never resume for 60 s
- **Expected**: partial image discarded, state idle.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2, E-3 |
| FR-3 | E-2 |
| FR-4 | E-4, E-5 |
| FR-5 | E-6 |
| FR-6 | E-5 |
| NFR-1 | E-1 |
| edge:dfu | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
