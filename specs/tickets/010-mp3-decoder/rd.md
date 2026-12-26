# 010: MP3 decoder

**Status:** ready

## Summary
MP3 (MPEG-1/2/2.5 Layer III) decoder, CBR and VBR, ID3v2 header skipping, with the LAME encoder delay and padding exposed for gapless playback. 

## Why
Local playback needs these formats. MP3 is the most common lossy format and already works in the old sketch.

## User stories
- As a listener, I want MP3 files to play correctly, so that my library works.

## Functional requirements
- **FR-1**: The decoder registers with the codec registry (ticket 008) for extension `.mp3`, MIME type `audio/mpeg`, an ID3v2 header or an MPEG sync word.
- **FR-2**: `decode <path>` on `test/mp3_44100.mp3` prints rate, bits, channels, frames, `rms_l` and `rms_r` in dBFS; rms values are within 0.5 dB of the manifest `rms_dbfs` and `frames` is within 2112 of the manifest frame count.
- **FR-3**: Decoding a 10 s fixture takes at most 50 % of its duration (`decode_ms` <= 5000) with the CPU at 240 MHz and the decoder on core 1.
- **FR-4**: `decode <path> seek <frame>` seeks to the requested frame (to the nearest earlier decodable frame for lossy formats, within one codec frame) and decodes the rest of the file without error, logging `codec: seek req=<f> got=<g>`.
- **FR-5**: Damaged or unsupported input returns an error, logs `codec: error <name>` and never crashes or hangs; a truncated stream decodes up to the truncation and then reports `codec: truncated frames=<n>`.
- **FR-6**: The decoder exposes `encoder_delay` and `padding` from the LAME/Xing tag in its `info` (0 if absent) and logs them as `codec: mp3 delay=<n> padding=<n>`.

## Non-functional requirements
- **NFR-1**: Decoder memory: working buffers in PSRAM except hot tables; no allocations in the decode loop after open.

## Edge cases & error handling
- Mono files: output duplicated to both channels.
- Zero-length file: `codec: error empty`.
- More than two channels: first two are used, `codec: warn downmix`.

## Out of scope
- Playback queue, tags, cover art, gapless trimming
- Formats of other tickets

## Affected areas
- `firmware/aka_walkman/components/aka_codec_mp3/`: new decoder component (registers itself with `AKA_DECODER`)

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_codec_mp3`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 004 (console)
- 008 (decoder framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: File decoders use only GPL-3.0-compatible open source; the closed `esp_audio_codec` and the Helix decoders are not used, because the firmware also links other GPL code that their licences do not allow; Library: minimp3 (CC0) instead of the old Helix `mp3dec`
