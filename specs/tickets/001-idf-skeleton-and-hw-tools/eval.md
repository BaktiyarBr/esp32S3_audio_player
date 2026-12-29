# 001: ESP-IDF project skeleton, board pins and hardware log tool: Evaluation

## Setup
1. Load ESP-IDF: `. ~/lib/esp-idf/export.sh`
2. In a fresh worktree run `cd firmware/aka_walkman && idf.py set-target esp32s3` once (skip if `sdkconfig` already exists).
3. Board checks need the board on `/dev/ttyUSB0`. Run every board command through `firmware/aka_walkman/tools/hwlog.sh`, which takes the board lock. If it exits 3 (`NO_BOARD`), report the check as BLOCKED, not FAIL.
4. The ticket's own build must come from this worktree: `cd firmware/aka_walkman && idf.py build`.

## Automated checks
- `cd firmware/aka_walkman && idf.py build` exits 0 with no compiler warnings in `main/` or `components/aka_*`
- Host tests (created by this ticket) exit 0: `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure`, including the new host tests this ticket adds

## Acceptance checks

### E-1: Project builds and fits (covers FR-1)
- **Type**: CLI
- **Steps**:
  1. `. ~/lib/esp-idf/export.sh && cd firmware/aka_walkman && idf.py set-target esp32s3 && idf.py build`
  2. `grep -E 'CONFIG_ESPTOOLPY_FLASHSIZE_32MB=y|CONFIG_SPIRAM_MODE_OCT=y|CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y|CONFIG_ESP_CONSOLE_UART_BAUDRATE=115200' firmware/aka_walkman/sdkconfig | wc -l`
- **Expected**: build exits 0; the grep prints `4`.

### E-2: Pin map complete and correct (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `grep -cE '^#define PIN_|PIN_[A-Z0-9_]+ *= *[0-9]+' firmware/aka_walkman/main/board_pins.h`
  2. Compare each name and number with the list in FR-2
- **Expected**: the count is 30 and every value equals the list in FR-2.

### E-3: check_pins.py good and bad (covers FR-3)
- **Type**: automated
- **Steps**:
  1. `python3 firmware/aka_walkman/tools/check_pins.py firmware/aka_walkman/main/board_pins.h; echo rc=$?`
  2. `python3 firmware/aka_walkman/tools/check_pins.py firmware/aka_walkman/tests/host/fixtures/bad_pins.h; echo rc=$?`
- **Expected**: first prints `rc=0`; second prints a message naming the offending pin and `rc=1`.

### E-4: Partition table matches layout (covers FR-4)
- **Type**: CLI
- **Steps**:
  1. `cd firmware/aka_walkman && idf.py partition-table | tee $TMPDIR/pt.txt`
  2. `grep -E '^(nvs|otadata|phy_init|recovery|ota_0|ota_1|assets|coredump)' $TMPDIR/pt.txt`
- **Expected**: all 8 named partitions listed; ota_0 and ota_1 have size 6M (0x600000), recovery 1M, assets 4M, coredump 512K; total end offset is at most 32 MB.

### E-5: Modules register without editing main (covers FR-5)
- **Type**: automated
- **Steps**:
  1. Host test: register three modules with priorities 200, 0 and 100 from separate source files, run the registry
  2. `firmware/aka_walkman/tools/hwlog.sh -f 12`
  3. `git diff --name-only HEAD -- firmware/aka_walkman/main` after adding a throw-away component that uses `AKA_MODULE` (then delete it)
- **Expected**: the test sees order 0, 100, 200; the log shows `core: module <name> init rc=ESP_OK` lines; the diff is empty although the throw-away module logged its init line.

### E-6: Shared I2C bus (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. Build with `CONFIG_AKA_DEBUG_I2C_SCAN=y` (option added by this ticket, default n, scans once at boot), then `firmware/aka_walkman/tools/hwlog.sh -f 12`
- **Expected**: the log shows `core: i2c scan` followed by `0x36` (fuel gauge) and no I2C driver error.

### E-7: Boot log and timing (covers FR-7)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 6 | tee $TMPDIR/boot.log`
  2. `grep -n 'aka_walkman: boot ok' $TMPDIR/boot.log`
  3. `grep -E 'aka_walkman: fw=.* idf=v6.1.* chip=ESP32-S3 flash=32 MB psram=16384 KB' $TMPDIR/boot.log`
- **Expected**: both greps match, exactly one `boot ok` line, and its timestamp `(<ms>)` in the log is below 3000.

### E-8: Host test harness (covers FR-8)
- **Type**: automated
- **Steps**:
  1. Run the project's Tests command
  2. `ctest --test-dir $TMPDIR/host-build -N`
- **Expected**: ctest passes and lists at least 2 tests (priority order, pin checks).

### E-9: hwlog.sh behaviour (covers FR-9)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh 8 "help" "@wait 2" | tail -5; echo rc=${PIPESTATUS[0]}`
  2. `firmware/aka_walkman/tools/hwlog.sh; echo rc=$?`
- **Expected**: first prints board output and `rc=0` (or `NO_BOARD` and `rc=3`, which is BLOCKED); second prints usage and `rc=2`.

### E-10: No warnings (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `cd firmware/aka_walkman && idf.py fullclean && idf.py build 2>&1 | grep 'warning:' | grep -cE 'main/|components/aka_'`
- **Expected**: prints 0.

### E-14: Per-component config and screen components (covers FR-10, FR-11)
- **Type**: CLI
- **Steps**:
  1. Add a temporary component `components/screens/aka_screen_tmp/` with one source file and a `sdkconfig.defaults` containing `CONFIG_FREERTOS_USE_TRACE_FACILITY=y`
  2. `cd firmware/aka_walkman && rm -f sdkconfig && idf.py build && grep -c '^CONFIG_FREERTOS_USE_TRACE_FACILITY=y' sdkconfig && ls build/esp-idf/aka_screen_tmp`
  3. Delete the temporary component
- **Expected**: build exits 0, grep prints 1 and the `aka_screen_tmp` build directory exists.

### E-15: Events and shutdown registry (covers FR-12, FR-13)
- **Type**: automated
- **Steps**:
  1. Host test compiles `aka_events.h` and references all 24 ids
  2. Host test registers shutdown handlers with priorities 300, 0, 100, where the last one sleeps past a 200 ms timeout
- **Expected**: all ids exist and are distinct; run order is 0, 100, 300 with `core: shutdown timeout` logged for the handler that overruns.

### E-16: Assets partition (covers FR-14)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12` with `assets/core/version.txt` committed by this ticket
- **Expected**: the log has `core: assets mounted files=<n>` with n at least 1.

## Edge case checks

### E-11: PSRAM missing (covers edge:psram)
- **Type**: human
- **Steps**:
  1. Build with `CONFIG_SPIRAM=n` temporarily, flash, observe serial
- **Expected**: (Skip on hardware; covered by code review.) The log says `FATAL psram not found` once and the board stays idle without rebooting.

### E-12: Failing module still boots (covers edge:module)
- **Type**: automated
- **Steps**:
  1. Host test registers a module whose init returns `ESP_FAIL`, runs the registry
- **Expected**: registry logs the failure, runs the other modules, and reports `degraded modules=1`.

### E-13: hwlog lock timeout (covers edge:lock)
- **Type**: CLI
- **Steps**:
  1. `LOCK=$(git rev-parse --path-format=absolute --git-common-dir)/aka_walkman_ttyUSB0.lock; flock "$LOCK" sleep 30 &`
  2. `HWLOG_LOCK_TIMEOUT=5 firmware/aka_walkman/tools/hwlog.sh 3; echo rc=$?`
- **Expected**: text `LOCK_TIMEOUT` and `rc=4` (the lock is taken before the board check, so this works without a board).

## Regression checks
- None (first ticket)

## Traceability
| Requirement | Evals |
|-------------|-------|
| FR-1 | E-1 |
| FR-2 | E-2 |
| FR-3 | E-3 |
| FR-4 | E-4 |
| FR-5 | E-5 |
| FR-6 | E-6 |
| FR-7 | E-7 |
| FR-8 | E-8 |
| FR-9 | E-9 |
| FR-10 | E-14 |
| FR-11 | E-14 |
| FR-12 | E-15 |
| FR-13 | E-15 |
| FR-14 | E-16 |
| NFR-1 | E-10 |
| edge:lock | E-13 |
| edge:module | E-12 |
| edge:psram | E-11 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-16 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
