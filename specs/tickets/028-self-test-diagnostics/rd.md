# 028: Boot self-test, system info, crash log and fault recovery

**Status:** ready

## Summary
A boot-time self-test of SD, DAC, fuel gauge, charger, display and PSRAM, a system information screen, a crash log written to SD from the core dump, task watchdogs and automatic recovery from DAC/I2S faults.

## Why
Hardware problems and crashes must be visible and survivable.

## User stories
- As the owner, I want to see what is broken and keep crash reports for fixing.
- As a listener, I want the player to recover from glitches by itself.

## Functional requirements
- **FR-1**: `selftest` (and automatically at boot after modules init) checks SD mount, DAC id, fuel gauge reading, charger status, LCD framebuffer write, and a 64 KB PSRAM walking-bit test, logs `selftest: sd=ok dac=ok gauge=ok charger=ok lcd=ok psram=ok` (each `ok` or `FAIL:<reason>`), and shows the failing item on screen as an error screen when any fail.
- **FR-2**: System info screen: firmware version and build date, free SD space, battery voltage and percent, chip and PSRAM sizes, uptime, and codec/DAC state; `sysinfo` prints the same with `sysinfo: key=value` lines.
- **FR-3**: On a panic the coredump goes to the coredump partition; at next boot the summary (reason, PC, backtrace, task name, uptime, firmware version) is written to `/sdcard/.aka/crash-<n>.txt` and the core dump erased; the last 5 crash files are kept. `crash list` prints them; `crash test` deliberately dereferences NULL and `crash hang` blocks the UI task (both only with `CONFIG_AKA_CRASH_TEST=y`).
- **FR-4**: Task watchdog 10 s on the audio feed, player and UI tasks; a stall logs `wdt: task=<name>` and reboots, with the reason saved in the crash file.
- **FR-5**: Recovery: if the DAC stops answering during playback or underruns exceed 50 in 1 s, (`AKA_EVENT_AUDIO_FAULT`, ticket 006) `aka_diag` calls `aka_audio_restart()` once, logs `recover: dac reinit ok|fail`, and resumes the track; after a second failure within 30 s it shows error E02 and stops.

## Non-functional requirements
- None

## Edge cases & error handling
- No SD card at crash time: summary kept in the partition until the card is present.
- Self-test items that cannot run (no battery): reported `n/a`, not FAIL.

## Out of scope
- Production test jig

## Affected areas
- `firmware/aka_walkman/components/aka_diag/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_sysinfo/`: system info screen

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_diag`, `aka_screen_sysinfo`: owned by other tickets

## Dependencies
- 003 (SD mount)
- 005 (DAC driver)
- 006 (audio engine and its hooks)
- 007 (power key and fuel gauge)
- 015 (player and session interface)
- 020 (LCD)
- 022 (UI framework)
- 026 (event, progress and error screens)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Crash files `crash-<n>.txt`, keep 5
