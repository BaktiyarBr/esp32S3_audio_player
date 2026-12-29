# Project profile

**Profile:** filled in

Every agent in this setup reads this file for the things that depend on your project: how to install, lint, build and start it, how to make a test account, and which user flows matter most. It ships empty on purpose. The first time you run `/write-tickets`, Claude reads your project, replaces every placeholder in double curly braces, shows you the result, and sets the line above to `**Profile:** filled in` once you confirm. The router won't route anything until it says `filled in`.

Wherever a command below needs a port, write `<port>`. Agents swap in their own (see Ports). Any command your project doesn't have is written as `none`, and agents skip that step.

- **App type:** CLI or library (embedded firmware). No server and no browser. Checks are build commands, host unit tests, and serial-log assertions on the real board. A few checks are marked `human` (listening to audio, looking at the LCD) and are done by the user after merge, not by workers.

## The app

- **What it is:** firmware for aka_walkman, a portable hi-fi audio player (ESP32-S3-WROOM-2 N32R16V + CS43131 DAC), with SD playback, Nokia 5110 UI, battery power, USB and Wi-Fi/AirPlay sink. Feature list: `docs/features.md`.
- **Stack:** C / C++ on ESP-IDF v6.1 (plain `idf.py`, installed at `~/lib/esp-idf`, tools in `~/lib/esp-idf-tools`), target `esp32s3`, FreeRTOS. Host unit tests with plain CMake + Unity.
- **Codebase map:** new firmware project at `firmware/aka_walkman/` (`main/`, `components/`, `tests/host/`, `sdkconfig.defaults`, `partitions.csv`). Pin map in `firmware/aka_walkman/main/board_pins.h`. Hardware docs: `README.md`, schematics `*.kicad_sch`, datasheets in `datasheets/`. Old Arduino sketch `firmware/player_250ohm/` and `firmware/kill_test/` are references only: do not edit them.
- **Read before writing code:** `docs/features.md` (sections 12 UI, 16 resource budget), the pin constants at the top of `firmware/player_250ohm/player_250ohm.ino`, `firmware/player_250ohm/cs43131.h`, `lcd5110.h`, and the ESP-IDF docs under `~/lib/esp-idf/docs` for any API used.

## Commands

All commands start from the project root and need ESP-IDF loaded first: `. ~/lib/esp-idf/export.sh`.

| What | Command |
|---|---|
| Install | none (ESP-IDF v6.1 already installed). Load it with `. ~/lib/esp-idf/export.sh` |
| Lint | none |
| Build | `. ~/lib/esp-idf/export.sh && cd firmware/aka_walkman && idf.py build` |
| Tests | `cmake -S firmware/aka_walkman/tests/host -B $TMPDIR/host-build && cmake --build $TMPDIR/host-build && ctest --test-dir $TMPDIR/host-build --output-on-failure` |
| Start the app on a port | none. To run on the board: `cd firmware/aka_walkman && idf.py -p /dev/ttyUSB0 flash`, then read the serial log (see Hardware) |
| App is up when | none for build-only checks. On the board: `esptool.py --port /dev/ttyUSB0 chip_id` prints `ESP32-S3`, and after flashing the serial log shows the line `aka_walkman: boot ok` within 10 s |

- **Fresh worktree setup:** `. ~/lib/esp-idf/export.sh`, then `idf.py set-target esp32s3` in `firmware/aka_walkman` on first build. No packages to install; managed components download on first build. `sdkconfig` is generated per folder from `sdkconfig.defaults`.
- **Local data is per folder:** yes. Each worktree has its own `build/` and `sdkconfig`.
- **One dev server per folder:** n/a (no server).
- **Build and dev server can run together in one folder:** n/a.

## Finding code

Use `trail` through Bash before grep or reading whole files (`graft` is the same tool, but its command does not run here):

- `trail ask "<task>" --source`: find and read the code for a task
- `trail grep "<literal>"`: every occurrence
- `trail skeleton <file>`: a file's functions without the bodies
- `trail callers <symbol> --depth all`: run before changing a shared function

If a symbol has no indexed callers, confirm with `git grep`: the graph can miss some.

## Hardware

- **Board:** one physical board, ESP32-S3-WROOM-2 N32R16V, on serial port `/dev/ttyUSB0` (CP2102N), 115200 baud console. Only one agent may use it at a time: run every flash or serial command through `firmware/aka_walkman/tools/hwlog.sh` (ticket 001), which locks `aka_walkman_ttyUSB0.lock` in the shared git directory (`/tmp` is read-only in the agent sandbox). If `/dev/ttyUSB0` does not exist or is not accessible, the check is `blocked`, not `FAIL`: say so in results.md.
- **Hardware checks are serial-log assertions:** flash, reset, capture the log for a fixed time with `timeout N` and assert on exact log lines. The firmware logs with ESP_LOG tags and a serial command console (115200) for driving tests.
- **Sandbox:** if it is on: inside the Claude Code sandbox `/dev/ttyUSB0` is not visible, so all board checks come out `blocked`. The user must let the board commands run outside it (for example `/sandbox exclude` for `hwlog.sh`) to get them checked.
- **Board facts (from `aka_walkman.net`):** the encoder push and the power button are one switch, seen only on IO17 through the LTC2954; the four MX keys are two resistor ladders on IO4/IO5 (ADC); SW5 is BOOT (IO0), SW6 is the chip reset; charger status, VBUS and SD card detect are not connected to the S3; the DAC's HP_DETECT pin was wired to the jack by hand after the netlist was made (the netlist still shows it grounded through R50), inverted: high = plugged, so `HPDETECT_INV` must be 1; the DAC interrupt pin is not connected; native USB (IO19/IO20) goes to port J2 and the CP2102N has its own port J5.
- **Safety:** never write to the board's flash without the ticket asking; never drive KILL (IO41), the 1.8 V rail enable (IO48) or the DAC reset (IO6) in a way the ticket does not say. Start any audio test at low volume (VOL_START = -30 dB); 0 dB is loud.
- **`human` checks** (listening, LCD look, button feel) are listed in eval.md as `Type: human`; the worker does not run them and marks them `HUMAN` in results.md.

## Ports

Not used: there is no server. The hardware lock above replaces it.

## Test accounts

- **How to create one:** none.
- **How to sign in to an existing one:** none.
- **Names:** none.
- **Extra URLs agents should know:** none. When a ticket adds the Wi-Fi web UI, its eval.md gives the URL (`http://walkman.local` or the device IP from the serial log).

## Core flows

The checks run after every merge, in order. Keep them to what a first-time builder would try.

1. Build: `idf.py build` exits 0 and the image fits the app partition.
2. Host tests: the Tests command exits 0.
3. Flash and boot: flash the image, reset; the serial log shows `aka_walkman: boot ok` and no `abort()`, `Guru Meditation` or `rst:0x` panic lines for 10 s.
4. Play a file: with the test SD card inserted, the serial command `play /sdcard/test.flac` logs `play: start` and, after 30 s, `underruns=0`.

## Patterns reviewers check

- All GPIO numbers come from `main/board_pins.h`; no raw pin numbers elsewhere. GPIO35-37 are reserved by the octal PSRAM and must never be used.
- The I2S feed task never blocks on SD, Wi-Fi, LCD or logging; audio ring buffers live in PSRAM, DMA buffers in internal RAM.
- Shared pieces from ticket 001 are used, not re-invented: `AKA_MODULE`, `AKA_SHUTDOWN`, event ids in `aka_events.h`, per-component `sdkconfig.defaults`, `assets/<component>/`.
- No closed codec (`esp_audio_codec`) and no library whose licence is not GPL-3.0 compatible.
- Optional features sit behind Kconfig flags named `CONFIG_AKA_<FEATURE>` so a build can drop them (flash and RAM budget, `docs/features.md` section 16).
- Only one USB-OTG role (device audio, mass storage) is active at a time.
- Every driver call checks its `esp_err_t` and logs the failure; no silent `ESP_ERROR_CHECK` abort on recoverable errors.
- Immutable data where practical: pass const structs, no shared mutable globals across tasks without a mutex or queue.
- The `.ino` sketches in `firmware/player_250ohm` and `firmware/kill_test` stay untouched.

## Files

- **Never commit:** `.job/`, `.claude/worktrees/`, `build/`, `managed_components/`, `sdkconfig`, `sdkconfig.old`, `*.bin` build outputs outside `firmware/backup/`.
- **Files tools rewrite on their own** (commit them with the work if they change, never count them as drift): `firmware/aka_walkman/dependencies.lock`.
