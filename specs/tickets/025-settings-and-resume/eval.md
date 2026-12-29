# 025: Settings menu, persistence and resume: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0` and the SD fixture pack from ticket 002 copied to the card (`/sdcard/test/...`, plus `/sdcard/test.flac`). Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Set and get (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 14 "settings set backlight 70" "settings get backlight" "settings get nosuchkey"`
- **Expected**: `70` printed with `OK`; unknown key gives `ERR unknown key`.

### E-2: Persist over reboot (covers FR-1, FR-2)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "settings set volume 44" "reboot"`
  2. `firmware/aka_walkman/tools/hwlog.sh 10 "settings get volume"`
- **Expected**: after the reboot `settings get volume` prints `44`.

### E-3: Resume (covers FR-3)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 50 "play /sdcard/test.flac" "seek 6000" "pause" "reboot"`
  2. `firmware/aka_walkman/tools/hwlog.sh 20`
- **Expected**: after reboot: `settings: resume file=/sdcard/test.flac pos_ms=` with a value between 5000 and 7500 and state paused.

### E-4: Menu screen (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "ui show settings" "lcd dump"`
- **Expected**: dump shows `SETTINGS` header and `Volume`, `EQ`, `Gain`, `Backlight` rows.

### E-5: Factory reset (covers FR-5)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 20 "settings set volume 77" "settings reset"`
  2. `firmware/aka_walkman/tools/hwlog.sh 12 "settings get volume"`
- **Expected**: after reset the volume is the default 30.

### E-6: String table (covers FR-6)
- **Type**: automated
- **Steps**:
  1. Host test: look up key `settings.title`; missing key
- **Expected**: found returns `SETTINGS`; missing returns the key name itself, no crash.

### E-7: Audio not blocked (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 60 "play /sdcard/test/flac_192000_24.flac" "settings set volume 40" "settings set volume 41"`
- **Expected**: `underruns=0`.

### E-9: Registration and secrets (covers FR-7)
- **Type**: automated
- **Steps**:
  1. Host test: register an int setting with range 0..10 and a SECRET string from a test component; set 11; set the secret; list
- **Expected**: 11 is rejected with `ERR out of range`; the list has both keys and shows `***` for the secret; one change event per accepted set.

## Edge case checks

### E-8: Corrupt NVS and missing file (covers edge:nvs)
- **Type**: automated
- **Steps**:
  1. Host test with a fake NVS that returns errors on open and on read; resume with a saved path that does not exist
- **Expected**: defaults are used and `settings: nvs error` is logged; `settings: resume skipped` is logged; no crash.

## Regression checks
- Host tests still pass (same command as above)
- Boot still works: `firmware/aka_walkman/tools/hwlog.sh -f 12` prints `aka_walkman: boot ok` and no `Guru Meditation`, `abort()` or `rst:0x` panic line

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1, E-2 |
| FR-2 | E-2 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-6 |
| FR-7 | E-9 |
| NFR-1 | E-7 |
| edge:nvs | E-8 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-9 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
