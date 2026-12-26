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
- **FR-1**: `aka_sd` initialises the SDMMC host with the pins from `board_pins.h` in 4-bit mode (DAT0-DAT3 are all wired to the S3), falling back to 1-bit if the card does not answer in 4-bit. The clock starts at 20 MHz and rises to 40 MHz if the card supports high speed; on CRC errors it steps down to 20 and then 10 MHz. The mode is logged as `sd: mounted fs=<FAT|exFAT> size_mb=<n> bus=<1|4>bit khz=<n>`.
- **FR-2**: FAT32 and exFAT cards both mount at `/sdcard` with long UTF-8 file names. ESP-IDF v6.1 hard-codes `FF_FS_EXFAT 0`, so the project carries a local copy of the IDF `fatfs` component at `components/fatfs/` whose only change is `FF_FS_EXFAT 1`; `docs/fatfs-patch.md` records the IDF version and the one-line diff. Mount runs at boot as a module.
- **FR-3**: No card: log `sd: no card` and keep running. `aka_sd` posts events `AKA_EVENT_SD_MOUNTED`, `AKA_EVENT_SD_REMOVED`, `AKA_EVENT_SD_ERROR` on the default event loop.
- **FR-4**: Console-free API plus debug functions: `aka_sd_mount()`, `aka_sd_unmount()` (flushes then unmounts), `aka_sd_is_mounted()`. A host-testable path helper `aka_sd_join()` rejects `..` segments and paths longer than 255 bytes.
- **FR-5**: A benchmark function `aka_sd_bench()` reads a 4 MB file and logs `sd: read_kBps=<n>`; with 4-bit mode the result is at least 4000, with 1-bit mode at least 1000.
- **FR-6**: After a read error the driver retries up to 3 times, logs `sd: read error rc=<name> retry=<n>`, and after the last retry posts `AKA_EVENT_SD_ERROR` without crashing or blocking other tasks for more than 1 s.
- **FR-7**: `aka_sd` registers a shutdown handler (`AKA_SHUTDOWN`, priority 200) that flushes and unmounts the card.

## Non-functional requirements
- **NFR-1**: Mount in under 2 s; sustained read speed sufficient for 192 kHz/24-bit FLAC (see FR-5).

## Edge cases & error handling
- Card removed while a file is open: file operations return errors and `AKA_EVENT_SD_REMOVED` is posted, no panic. There is no card-detect pin (DET is unconnected), so removal is noticed on a failed access or by a 2 s status poll while no file is open.
- Card re-inserted: remount works without reboot (checked by the user).
- Unsupported file system (NTFS): log `sd: unsupported fs` and do not mount.

## Out of scope
- Library scanning, playback, USB mass storage
- Card-detect hardware (none is present)

## Affected areas
- `firmware/aka_walkman/components/aka_sd/`: new component
- `firmware/aka_walkman/components/fatfs/`: local copy of the IDF component with exFAT enabled
- `docs/fatfs-patch.md`: what was changed and why

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_sd`, `fatfs`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 002 (fixture pack)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Bench file is `/sdcard/test/wav_192000_24.wav`; There is no console command for the bench; this ticket adds a boot-time `CONFIG_AKA_SD_BENCH_AT_BOOT` flag (default n) that runs the bench once
