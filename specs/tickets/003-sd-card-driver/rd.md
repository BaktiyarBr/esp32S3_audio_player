# 003: SD card driver and FAT/exFAT mount

**Status:** ready

## Summary
Component `aka_sd` mounts the SD card at `/sdcard` over SDMMC with the fastest bus width and clock the board wiring allows, supports FAT32 and exFAT, and reports mount, removal and error events.

## Why
All local music comes from the SD card, so reads must be fast enough for 24-bit/192 kHz files and survive card removal.

## User stories
- As a listener, I want the player to read my SD card, so that I can play my music.
- As a firmware developer, I want SD events, so that playback can stop safely when the card is pulled.

## Functional requirements
- **FR-1**: `aka_sd` initialises the SDMMC host with the pins from `board_pins.h`. If DAT1-DAT3 are wired to the S3 in `aka_walkman.net` it uses 4-bit mode, otherwise 1-bit mode; clock starts at 20 MHz and rises to 40 MHz (4-bit) or 20 MHz (1-bit) if the card reports high-speed support. The chosen mode and clock are logged as `sd: mounted fs=<FAT|exFAT> size_mb=<n> bus=<1|4>bit khz=<n>`.
- **FR-2**: Both FAT32 and exFAT cards mount at `/sdcard` (long file names and UTF-8 names enabled). Mount happens at boot as a module; the mount takes under 2 s.
- **FR-3**: No card: log `sd: no card` and keep running. `aka_sd` posts events `AKA_EVENT_SD_MOUNTED`, `AKA_EVENT_SD_REMOVED`, `AKA_EVENT_SD_ERROR` on the default event loop.
- **FR-4**: Console-free API plus debug functions: `aka_sd_mount()`, `aka_sd_unmount()` (flushes then unmounts), `aka_sd_is_mounted()`. A host-testable path helper `aka_sd_join()` rejects `..` segments and paths longer than 255 bytes.
- **FR-5**: A benchmark function `aka_sd_bench()` reads a 4 MB file and logs `sd: read_kBps=<n>`; with 4-bit mode the result is at least 4000, with 1-bit mode at least 1000.
- **FR-6**: After a read error the driver retries up to 3 times, logs `sd: read error rc=<name> retry=<n>`, and after the last retry posts `AKA_EVENT_SD_ERROR` without crashing or blocking other tasks for more than 1 s.

## Non-functional requirements
- **NFR-1**: Mount in under 2 s; sustained read speed sufficient for 192 kHz/24-bit FLAC (see FR-5).

## Edge cases & error handling
- Card removed while a file is open: file operations return errors, `AKA_EVENT_SD_REMOVED` is posted, no panic.
- Card re-inserted: remount works without reboot (checked by the user).
- Unsupported file system (NTFS): log `sd: unsupported fs` and do not mount.

## Out of scope
- Library scanning, playback, USB mass storage
- Card-detect hardware (none is present)

## Affected areas
- `firmware/aka_walkman/components/aka_sd/`: new component
- `firmware/aka_walkman/components/aka_core/`: only to add the three event ids if not present

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_sd: owned by other tickets

## Dependencies
- 001 (skeleton and pin map)
- 002 (fixture files for the benchmark)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Bench file is `/sdcard/test/wav_192000_24.wav`; Console commands for bench are added by ticket 004; this ticket adds a boot-time `CONFIG_AKA_SD_BENCH_AT_BOOT` flag (default n) that runs the bench once
