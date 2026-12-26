# 014: DSD (DSF/DFF) playback via DoP

**Status:** ready

## Summary
Parse DSF and DFF files (DSD64 and DSD128) and play them through the CS43131 using DSD-over-PCM (DoP) at 176.4 kHz or 352.8 kHz carrier rate. Native DSD is not possible on this board: the DAC's DSD pins are unconnected.

## Why
DSD is a stated feature of the player and the CS43131 supports it.

## User stories
- As an audiophile, I want to play my DSD files without conversion, so that I hear them natively.

## Functional requirements
- **FR-1**: `aka_dsd` parses DSF (little-endian blocks, LSB-first bit order, per-channel block layout) and DFF (DSDIFF, big-endian chunks, MSB-first), reports DSD rate (2.8224 or 5.6448 MHz), channels and sample frames.
- **FR-2**: DoP packing: 16 DSD bits per channel per 24-bit PCM word with alternating marker bytes `0x05`/`0xFA` and the carrier rate DSD rate / 16 (176400 Hz for DSD64, 352800 Hz for DSD128), sent through the audio output engine (ticket 006) with the DAC in DoP mode (`aka_cs43131_set_dop`, ticket 005). The engine is opened with `AKA_AUDIO_BITPERFECT` so the words stay bit-exact, and volume is set only in the DAC. The files also register as a decoder so `play` (ticket 015) can use them.
- **FR-3**: Console `dsd <path>` plays the file; it logs `dsd: dop rate=<carrier> channels=2 marker_ok=1` at start and `dsd: done frames=<n> underruns=<n>` at the end.
- **FR-4**: The DoP word stream is bit-exact: a host tool `tools/dop_crc.py <file>` computes the CRC-32 of the first 100000 DoP words; the device logs `dsd: crc32_first100k=<hex>` and the values match.
- **FR-5**: Mute and unmute around the transition PCM↔DSD so no loud pop reaches the headphones; if the DAC needs a mode switch, it is done while muted.
- **FR-6**: DSD files are skipped with `dsd: unsupported rate` for DSD256 and above.

## Non-functional requirements
- **NFR-1**: Zero underruns over a 10 s DSD64 file.

## Edge cases & error handling
- DFF with compressed DST: `dsd: DST unsupported`, no crash.
- Odd channel count or mono: `dsd: unsupported channels`.

## Out of scope
- Library integration and tags (tickets 017-018)
- DSD to PCM conversion on the S3

## Affected areas
- `firmware/aka_walkman/components/aka_dsd/`: new component
- `firmware/aka_walkman/tools/dop_crc.py`: host verification tool

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_dsd`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 004 (console)
- 005 (DAC driver)
- 006 (audio engine and its hooks)
- 008 (decoder framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: DoP only; both DSD64 and DSD128 are required
