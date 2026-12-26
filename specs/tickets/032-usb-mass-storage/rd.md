# 032: USB mass storage of the SD card

**Status:** ready

## Summary
Expose the SD card to a computer as a USB drive (TinyUSB MSC) so music can be copied, with safe hand-over between the player and the host.

## Why
Copying music over USB is the simplest way to fill the card.

## User stories
- As the owner, I want to plug the player into a computer and copy music.

## Functional requirements
- **FR-1**: Mode `usb_storage` (via the mode manager, ticket 035) starts TinyUSB MSC on the S3 USB OTG pins, presents the card as a removable drive with the card's real size, and logs `usb: msc ready size_mb=<n>`.
- **FR-2**: While the host owns the card the player unmounts `/sdcard`, stops playback and the library, and shows `USB STORAGE` on the display; leaving the mode (host ejects or `mode set local`) remounts the card and triggers an incremental library scan.
- **FR-3**: If the host has not ejected cleanly the player runs a FAT consistency check before mounting and logs `sd: dirty bit cleared` or `sd: repaired`.
- **FR-4**: Read speed of at least 1.5 MB/s and write speed of at least 1 MB/s measured by a host copy of a 100 MB file.

## Non-functional requirements
- None

## Edge cases & error handling
- USB cable removed while the host is writing: the next mount runs the dirty check.
- Not a supported mode (no wiring): `usb: msc unavailable` with the reason from `docs/usb-feasibility.md`.

## Out of scope
- Audio over USB (033, 034)
- exFAT repair beyond a dirty-bit check

## Affected areas
- `firmware/aka_walkman/components/aka_usb_msc/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_usb_msc: owned by other tickets

## Dependencies
- 031 (must say MSC is possible), 003, 035

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Needs the answer of 031; if 031 says `not possible` the ticket is closed with no build
