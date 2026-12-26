# 028: Boot self-test, system info, crash log and fault recovery: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Self-test line (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "selftest"`
- **Expected**: `selftest: sd=ok dac=ok gauge=ok charger=ok lcd=ok psram=ok` (an item that is absent shows `n/a` or `FAIL:` with a reason).

### E-2: Failure shown (covers FR-1)
- **Type**: human
- **Steps**:
  1. Boot with the SD card removed
- **Expected**: `selftest: sd=FAIL:no card` and the error screen `E01 NO SD`.

### E-3: Sysinfo (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "sysinfo" "ui show sysinfo" "lcd dump"`
- **Expected**: `sysinfo: fw=`, `sysinfo: sd_free_mb=`, `sysinfo: batt_mv=` lines; dump shows a header `SYSINFO`.

### E-4: Crash log (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_CRASH_TEST=y`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 20 "crash test"`
  3. `firmware/aka_walkman/tools/hwlog.sh 20 "crash list"`
- **Expected**: after the crash and reboot `crash list` shows one `crash-1.txt` entry and the file on the SD card contains `Guru Meditation` or the reason `LoadProhibited`, a backtrace and the firmware version.

### E-5: Watchdog (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_CRASH_TEST=y`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 40 "crash hang"`
- **Expected**: `wdt: task=` followed by a reboot and `boot ok` again within 20 s.

### E-6: Recovery logic (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test with fake DAC: ack fails once then OK; fails twice within 30 s
- **Expected**: first case logs `recover: dac reinit ok` and continues; second ends with error E02 and stop.

## Edge case checks

### E-7: No battery (covers edge:nobatt)
- **Type**: automated
- **Steps**:
  1. Host test: fuel gauge no ACK
- **Expected**: selftest reports `gauge=n/a` and the overall result is not a failure.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-3 |
| FR-3 | E-4 |
| FR-4 | E-5 |
| FR-5 | E-6 |
| edge:nobatt | E-7 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-7 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
