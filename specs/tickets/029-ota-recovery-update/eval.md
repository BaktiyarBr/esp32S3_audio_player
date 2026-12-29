# 029: OTA update, recovery app and SD card update: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Sign and verify on host (covers FR-1)
- **Type**: automated
- **Steps**:
  1. Host test: sign a dummy image with the test key, verify, flip one byte, verify
- **Expected**: first verify passes, second fails.

### E-2: SD update, newer version (covers FR-2, FR-3)
- **Type**: CLI
- **Steps**:
  1. Build the project with `AKA_VERSION=0.0.1`, flash it; build `AKA_VERSION=0.0.2`, sign, copy to `/sdcard/update/` (the worker uses `ota sd` after placing the file by host copy if the card is accessible, else BLOCKED)
  2. `firmware/aka_walkman/tools/hwlog.sh -f 90 "ota sd"`
- **Expected**: log has `ota: update ok version=0.0.2 slot=ota_1` and after the reboot `aka_walkman: fw=0.0.2`.

### E-3: Bad signature and old version (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. Corrupt one byte of the `.sig` and retry; then try image 0.0.1 over 0.0.2
  2. `firmware/aka_walkman/tools/hwlog.sh -f 60 "ota sd"`
- **Expected**: `ota: signature invalid` and no slot change; `ota: version not newer`.

### E-4: Rollback (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. Build a 0.0.3 image that crashes right after boot (`CONFIG_AKA_OTA_TEST_CRASH=y`), sign, install
  2. `firmware/aka_walkman/tools/hwlog.sh -f 90`
- **Expected**: `ota: rollback` appears and the running version is 0.0.2 again.

### E-5: Recovery app (covers FR-5)
- **Type**: human
- **Steps**:
  1. Put a signed update on the card, run `ota recovery`
  2. Restart, then power up while holding MX1
- **Expected**: both times the display shows `RECOVERY`; the update is installed and the main firmware starts.

### E-6: Power loss (covers FR-6)
- **Type**: human
- **Steps**:
  1. Pull power during an SD update, then power on
- **Expected**: the old firmware boots normally.

### E-7: Docs (covers FR-7)
- **Type**: automated
- **Steps**:
  1. `test -f docs/ota.md && grep -c -i 'secure boot' docs/ota.md`
- **Expected**: file exists and mentions secure boot at least once.

### E-8: Install time (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 120 "ota sd"`
- **Expected**: log timestamps from the first `ota:` line to `update ok` differ by at most 60000 ms.

### E-10: Recovery size and entry logic (covers FR-5)
- **Type**: automated
- **Steps**:
  1. `cd firmware/recovery && idf.py set-target esp32s3 && idf.py build && stat -c %s build/recovery.bin`
  2. Host test of the boot decision: MX1 held, not held, both slots invalid
- **Expected**: build exits 0 and the size is at most 1048576; the decision is recovery, main, recovery.

## Edge case checks

### E-9: Missing sig and wrong board (covers edge:sig)
- **Type**: automated
- **Steps**:
  1. Host test: no `.sig`; header with another board id
- **Expected**: `signature missing`; `board mismatch`.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2, E-3 |
| FR-3 | E-2 |
| FR-4 | E-4 |
| FR-5 | E-5, E-10 |
| FR-6 | E-6 |
| FR-7 | E-7 |
| NFR-1 | E-8 |
| edge:sig | E-9 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-10 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
