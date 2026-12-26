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

### E-2: Pin map complete and clean (covers FR-2)
- **Type**: CLI
- **Steps**:
  1. `grep -c 'define PIN_' firmware/aka_walkman/main/board_pins.h`
  2. `grep -E 'PIN_(I2C_SDA|I2C_SCL|DAC_RST|RAIL_1V8|KILL|PWR_INT|I2S_BCLK|I2S_LRCK|I2S_DOUT|SD_CLK|SD_CMD|SD_D0|LCD_RST|LCD_CE|LCD_DC|LCD_DIN|LCD_CLK|LCD_BL|ENC_A|ENC_B)\b' firmware/aka_walkman/main/board_pins.h | wc -l`
- **Expected**: the first count is at least 28; the second prints `20` or more (every named pin present). Values for I2C SDA=1, SCL=2, DAC_RST=6, RAIL_1V8=48, KILL=41, I2S_BCLK=15, I2S_LRCK=16, I2S_DOUT=7, SD_CLK=38, SD_CMD=42, SD_D0=39, LCD_RST=9, LCD_CE=10, LCD_DC=11, LCD_DIN=12, LCD_CLK=13, LCD_BL=47, ENC_A=18, ENC_B=8 match the old sketch.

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
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12`
  2. `git diff --stat HEAD -- firmware/aka_walkman/main/app_main.c | tail -1` after adding a throw-away component with `AKA_MODULE` (the worker's own test module under `tests/`, not committed)
- **Expected**: the log contains `core: module <name> init rc=ESP_OK` lines in ascending priority order, and `app_main.c` was not edited to register the test module.

### E-6: Shared I2C bus (covers FR-6)
- **Type**: CLI
- **Steps**:
  1. `firmware/aka_walkman/tools/hwlog.sh -f 12 "i2cscan"` (the worker adds a small `i2cscan` debug command, or logs a scan at boot behind `CONFIG_AKA_DEBUG_I2C_SCAN`)
- **Expected**: the log shows `core: i2c scan` followed by at least one address line `0x..` (DAC, fuel gauge or charger respond) and no `I2C` driver error.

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
  1. `firmware/aka_walkman/tools/hwlog.sh 3 "help" | tail -5; echo rc=${PIPESTATUS[0]}`
  2. `firmware/aka_walkman/tools/hwlog.sh; echo rc=$?`
- **Expected**: first run prints board output for about 3 s and `rc=0` (or `NO_BOARD` and `rc=3` when no board); the second prints usage and `rc=2`.

### E-10: Boot time and warnings (covers NFR-1)
- **Type**: CLI
- **Steps**:
  1. `cd firmware/aka_walkman && idf.py build 2>&1 | grep -c 'warning:'`
  2. `firmware/aka_walkman/tools/hwlog.sh -f 6 | grep 'boot ok'`
- **Expected**: warning count is 0 for files under `main/` and `components/aka_*`; the `boot ok` line has a timestamp below 3000 ms.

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
  1. In one shell: `flock /tmp/aka_walkman_ttyUSB0.lock sleep 200 &`
  2. `firmware/aka_walkman/tools/hwlog.sh 3; echo rc=$?` (the worker may shorten the timeout with `HWLOG_LOCK_TIMEOUT=5`)
- **Expected**: exit code 4 and text `LOCK_TIMEOUT`.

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
| NFR-1 | E-10 |

## Definition of done
- [ ] All automated checks pass
- [ ] All acceptance and edge checks E-1…E-13 pass (`human` checks are marked HUMAN in results.md and left to the user)
- [ ] No items from "Out of scope" were built
