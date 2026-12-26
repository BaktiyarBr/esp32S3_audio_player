# 001: ESP-IDF project skeleton, board pins and hardware log tool

**Status:** ready

## Summary
Create the ESP-IDF v6.1 project `firmware/aka_walkman/` for the ESP32-S3-WROOM-2 N32R16V: build config, pin map, partition table, a module registry so features add themselves without editing `app_main`, a shared I2C bus, a host-test harness and `tools/hwlog.sh` that every later ticket uses to check the real board.

## Why
Every other ticket builds on this. Without a shared pin map, partition table, registration mechanism and board-log tool, parallel workers would collide in `app_main.c`, invent their own pins and have no common way to prove behaviour on the board.

## User stories
- As a firmware developer, I want one project skeleton, so that each feature lands in its own component.
- As a worker agent, I want `hwlog.sh`, so that I can flash the board and assert on its serial log without racing other agents.

## Functional requirements
- **FR-1**: `firmware/aka_walkman/` is an ESP-IDF project for target `esp32s3`; `idf.py build` exits 0. `sdkconfig.defaults` sets: flash 32 MB, octal PSRAM at 80 MHz (16 MB), CPU 240 MHz, console on UART0 at 115200, FreeRTOS tick 1000 Hz, `-Wall -Wextra` for project code.
- **FR-2**: `main/board_pins.h` defines every GPIO as a named constant, taken from the constants at the top of `firmware/player_250ohm/player_250ohm.ino` and from `aka_walkman.net` (I2C SDA/SCL, DAC reset, 1.8 V rail enable, KILL, INT, I2S BCLK/LRCK/DOUT, SD CLK/CMD/DAT0-3 where wired, LCD RST/CE/DC/DIN/CLK/BL, encoder A/B/switch, the four Cherry MX keys, the two tactile buttons). A pin that is not found in the sketch or the netlist is left out and listed in `docs/pin-gaps.md`, never guessed.
- **FR-3**: `tools/check_pins.py <header>` exits 1 if the header assigns GPIO 35, 36 or 37 (octal PSRAM) or assigns one GPIO to two names, and exits 0 otherwise. `ctest` runs it on `board_pins.h` (must exit 0) and on `tests/host/fixtures/bad_pins.h` (must exit 1).
- **FR-4**: `partitions.csv` follows `docs/features.md` section 16: nvs, otadata, phy_init, one 1 MB recovery app partition (type app, subtype factory), ota_0 6 MB, ota_1 6 MB, a 4 MB LittleFS data partition named `assets`, and a 512 KB coredump partition. The remaining flash is left unallocated. `idf.py partition-table` succeeds.
- **FR-5**: Component `components/aka_core` provides the macro `AKA_MODULE(name, init_fn, priority)`. At boot, before `app_main` returns, all registered modules run `init_fn` in ascending priority and each logs `core: module <name> init rc=<esp_err_t name>`. A new component can register itself without any edit to `main/`. A host test shows modules run in priority order.
- **FR-6**: `aka_core` provides `aka_i2c_bus()` returning a lazily created I2C master bus handle on the board's SDA/SCL pins at 400 kHz, shared by all drivers.
- **FR-7**: At boot the firmware logs exactly one line `aka_walkman: boot ok` after all modules initialised, preceded by `aka_walkman: fw=<version> idf=<version> chip=ESP32-S3 flash=<n> MB psram=<n> KB`. Boot reaches `boot ok` within 3 s of reset.
- **FR-8**: `tests/host/CMakeLists.txt` builds every `components/*/host_tests/*.c` using Unity from `$IDF_PATH/components/unity/unity`, and registers each as a ctest. `ctest` runs at least the priority-order test and the pin checks from FR-3.
- **FR-9**: `tools/hwlog.sh [-f] <seconds> ["console line" ...]` runs under `flock /tmp/aka_walkman_ttyUSB0.lock`, optionally flashes first (`-f`, `idf.py -p /dev/ttyUSB0 flash`), resets the board, sends each console line 1 s apart after boot, prints everything the board writes for `<seconds>` seconds to stdout, and exits 0. If `/dev/ttyUSB0` is missing it prints `NO_BOARD` and exits 3.

## Non-functional requirements
- **NFR-1**: Cold boot to `boot ok` in under 3 s; build is warning-free for project code.

## Edge cases & error handling
- PSRAM not detected: log `aka_walkman: FATAL psram not found` once and stop in an idle loop (no reboot loop).
- A module's `init_fn` returns an error: log it with its name, continue booting the other modules, still print `boot ok` followed by `aka_walkman: degraded modules=<n>`.
- `hwlog.sh` called while another agent holds the lock: waits up to 120 s, then exits 4 with `LOCK_TIMEOUT`.
- `hwlog.sh` with no seconds argument: prints usage and exits 2.

## Out of scope
- Any peripheral driver (DAC, SD, LCD, ...) or console commands
- OTA logic, bootloader changes, secure boot
- Wi-Fi, BLE, USB

## Affected areas
- `firmware/aka_walkman/`: whole new project: `CMakeLists.txt`, `sdkconfig.defaults`, `partitions.csv`, `main/`, `components/aka_core/`, `tests/host/`, `tools/`
- `docs/pin-gaps.md`: pins not found in sketch or netlist (only if any)
- `.gitignore`: already updated for build output; extend only if needed

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket

## Dependencies
- None

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`; GPIO map comes from the old sketch and the KiCad netlist, never guessed
- **Decided by the ticket writer**: Module priority scale: 0-99 core, 100-199 drivers, 200-299 services, 300+ features; `hwlog.sh` resets the board by toggling DTR/RTS through pyserial; if the CP2102N does not wire them, it falls back to `esptool.py --after hard_reset chip_id`; Unity is used straight from ESP-IDF, nothing vendored
