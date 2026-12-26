# 008: Decoder framework with WAV and AIFF

**Status:** ready

## Summary
Component `aka_codec` defines the decoder interface and registry used by all file decoders, the `decode` console command, and implements PCM WAV and AIFF.

## Why
All format tickets plug into one interface. The `decode` command gives bit-exact, automatable checks for every decoder.

## User stories
- As a decoder author, I want one interface, so that playback code does not care about the format.

## Functional requirements
- **FR-1**: `aka_codec` defines `struct aka_decoder_ops { open, info, read, seek, close }` and `AKA_DECODER(name, extensions, mime_types, probe_fn, ops)` for registration without editing other components. `open` receives an `aka_src_t *` byte source (`read`, `seek`, `tell`, `size`, `close`, and a `seekable` flag), never a path. `info` returns sample rate, bit depth, channels, total frames (0 if unknown), encoder delay and padding. `read` returns 32-bit left-aligned interleaved frames.
- **FR-2**: `aka_codec_open(path)` wraps the file with `aka_src_file_open()` and calls `aka_codec_open_src(src, hint)`, where the hint is a file extension or MIME type. It picks a decoder by hint, then confirms with its probe on the first 64 bytes; if the hint is wrong but another decoder's probe matches, it uses that one and logs `codec: ext mismatch`. Non-seekable sources work for every decoder that can play without seeking.
- **FR-3**: WAV decoder: PCM 8/16/24/32-bit, IEEE float 32-bit (converted to 32-bit int), `WAVE_FORMAT_EXTENSIBLE`, RIFF chunks in any order, data size 0 or oversized (streams) handled by file length.
- **FR-4**: AIFF decoder: PCM 8/16/24/32-bit big-endian, AIFC with `NONE`/`sowt`.
- **FR-5**: Console command `decode <path> [seek <frame>]` decodes the entire file (or from the seek point) without playing and prints `codec: file=<name> rate=<n> bits=<n> ch=<n> frames=<n> decode_ms=<n> crc32=<hex> rms_l=<dbfs> rms_r=<dbfs>` where crc32 is over the 32-bit little-endian samples read, then `OK`.
- **FR-6**: Other tickets can add formats by registering only; adding a decoder requires no edit in `aka_codec`.

## Non-functional requirements
- **NFR-1**: WAV decode at 192 kHz/24-bit runs at least 10× faster than real time.

## Edge cases & error handling
- Unknown extension and unknown magic: `ERR unsupported`.
- WAV with odd-sized chunks (pad byte): handled.
- File shorter than header: `ERR truncated`.

## Out of scope
- Any compressed format
- Tags and cover art (ticket 017)

## Affected areas
- `firmware/aka_walkman/components/aka_codec/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_codec`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 002 (fixture pack)
- 003 (SD mount)
- 004 (console)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Decoders read from an abstract byte source so network tickets (040-045) reuse them; Internal format: int32 left-aligned, interleaved, 1 or 2 channels (mono expanded by the player later)
