# 034: USB host: play to USB earphones or a USB DAC: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Earphones play (covers FR-1, FR-2)
- **Type**: human
- **Steps**:
  1. `mode set usb_host`, plug USB-C earphones, `play /sdcard/test.flac`
- **Expected**: audio comes out of the earphones, jack is silent; log line `usb: host device=` with rate and bits.

### E-2: Sink routing logic (covers FR-2)
- **Type**: automated
- **Steps**:
  1. Host test: switch sink to USB and back with a fake sink; check DAC power-down/up calls
- **Expected**: audio frames go only to the active sink; DAC power calls happen in the right order.

### E-3: Volume and buttons (covers FR-3, FR-4)
- **Type**: human
- **Steps**:
  1. Use the earphone's volume and play/pause buttons
- **Expected**: volume changes and playback toggles.

### E-4: Unplug (covers FR-2)
- **Type**: human
- **Steps**:
  1. Unplug during playback
- **Expected**: playback pauses or moves to the jack without a crash.

### E-6: Underruns (covers NFR-1)
- **Type**: human
- **Steps**:
  1. Play for 10 minutes and read `usb stats`
- **Expected**: underruns 1 or fewer.

### E-7: Power path (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test with `CONFIG_AKA_USB_VBUS=n`
- **Expected**: mode logs `usb: host needs vbus power` and stops.

## Edge case checks

### E-5: Unsupported device (covers edge:unsupported)
- **Type**: human
- **Steps**:
  1. Plug in a USB stick
- **Expected**: `usb: unsupported device`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-7 |
| FR-2 | E-1, E-2, E-4 |
| FR-3 | E-3 |
| FR-4 | E-3 |
| NFR-1 | E-6 |
| edge:unsupported | E-5 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
