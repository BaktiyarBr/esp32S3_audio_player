# 032: USB mass storage of the SD card: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Host sees the drive (covers FR-1, FR-2)
- **Type**: human
- **Steps**:
  1. Plug USB into a computer after `mode set usb_storage`
- **Expected**: the card appears as a drive of the right size; the display shows `USB STORAGE`; `usb: msc ready` in the log.

### E-2: Copy speed (covers FR-4)
- **Type**: human
- **Steps**:
  1. Copy a 100 MB file both ways and time it
- **Expected**: at least 0.7 MB/s read and 0.5 MB/s write.

### E-3: Return to player (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 30 "mode set usb_storage" "mode set local" "lib stats"`
- **Expected**: after the second command `sd: mounted` and `lib: scan` lines appear.

### E-4: Dirty bit logic (covers FR-3)
- **Type**: automated
- **Steps**:
  1. Host test with a FAT image whose dirty bit is set
- **Expected**: the flag is cleared and `sd: dirty bit cleared` is logged; a clean image is untouched.

### E-6: Not available path (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test with `CONFIG_AKA_USB_AVAILABLE=n`
- **Expected**: the mode returns `usb: msc unavailable`.

## Edge case checks

### E-5: Unplug during write (covers edge:unplug)
- **Type**: human
- **Steps**:
  1. Unplug the cable while copying; then reconnect
- **Expected**: no crash; the next mount reports `sd: dirty bit cleared`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-6 |
| FR-2 | E-1, E-3 |
| FR-3 | E-4 |
| FR-4 | E-2 |
| edge:unplug | E-5 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-6 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
