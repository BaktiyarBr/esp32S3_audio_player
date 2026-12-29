# 033: USB audio device (DAC mode) for iPhone 15+ and computers: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Descriptor and enumeration (covers FR-1)
- **Type**: human
- **Steps**:
  1. `mode set usb_dac`, plug into a Linux computer, `aplay -l` and `lsusb -v | grep -i -A5 'Audio'`
- **Expected**: a card named `aka_walkman`; 16-bit format with six rates, 24-bit format with 44.1, 48, 88.2 and 96 kHz.

### E-2: Play from host at each rate (covers FR-1, FR-2)
- **Type**: human
- **Steps**:
  1. `speaker-test` or `aplay` a sine at 44.1 kHz/24-bit, 96 kHz/24-bit and 192 kHz/16-bit from the computer
- **Expected**: tone audible; `usb: uac rate=` lines for each; no clicks at switches.

### E-3: iPhone (covers FR-1, FR-5)
- **Type**: human
- **Steps**:
  1. Connect an iPhone 15 or later with a USB-C cable and play music
- **Expected**: audio plays through the player; unplugging fades out; replugging resumes.

### E-4: Volume control (covers FR-3)
- **Type**: human
- **Steps**:
  1. Change the volume in the host's sound settings
- **Expected**: loudness follows; the player keys do nothing in this mode; display shows `USB DAC`.

### E-5: Drift over 10 minutes (covers FR-4, NFR-1)
- **Type**: CLI
- **Steps**:
  1. Computer plays a 10 minute tone with `aplay -D hw:aka_walkman`
  2. `firmware/aka_walkman/tools/hwlog.sh 700 "usb stats"`
- **Expected**: `usb: uac stats underruns=` plus `overflows=` is 2 or less; latency estimate in the log 60 ms or less.

### E-6: Rate and format rules (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: descriptor builder output
- **Expected**: 24-bit appears only up to 96 kHz; no 32-bit format; no endpoint packet above 1023 bytes.

## Edge case checks

### E-7: Charger without host (covers edge:nohost)
- **Type**: human
- **Steps**:
  1. Connect a plain USB charger
- **Expected**: `usb: no host`, no crash.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2, E-3, E-6 |
| FR-2 | E-2 |
| FR-3 | E-4 |
| FR-4 | E-5 |
| FR-5 | E-3 |
| NFR-1 | E-5 |
| edge:nohost | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
