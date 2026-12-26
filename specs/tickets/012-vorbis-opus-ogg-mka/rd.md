# 012: Ogg Vorbis, Opus and Matroska audio decoder

**Status:** ready

## Summary
Ogg container with Vorbis and Opus decoders (Opus output at 48 kHz), plus a minimal Matroska/MKA demuxer for FLAC, Vorbis and Opus tracks.

## Why
Local playback needs these formats. Open lossy formats and common containers.

## User stories
- As a listener, I want Ogg files to play correctly, so that my library works.

## Functional requirements
- **FR-1**: The decoder registers with the codec registry (ticket 008) for extensions `.ogg`, `.opus`, `.mka`, MIME types `audio/ogg` and `audio/opus`, `OggS` or an EBML header.
- **FR-2**: `decode <path>` on `test/vorbis_44100.ogg` and `test/opus_48000.opus` prints rate, bits, channels, frames, `rms_l` and `rms_r` in dBFS; rms values are within 0.5 dB of the manifest `rms_dbfs` and `frames` is within 2112 of the manifest frame count.
- **FR-3**: Decoding a 10 s fixture takes at most 50 % of its duration (`decode_ms` <= 5000) with the CPU at 240 MHz and the decoder on core 1.
- **FR-4**: `decode <path> seek <frame>` seeks to the requested frame (to the nearest earlier decodable frame for lossy formats, within one codec frame) and decodes the rest of the file without error, logging `codec: seek req=<f> got=<g>`.
- **FR-5**: Damaged or unsupported input returns an error, logs `codec: error <name>` and never crashes or hangs; a truncated stream decodes up to the truncation and then reports `codec: truncated frames=<n>`.
- **FR-6**: `test/mka_flac.mka` (FLAC in Matroska) decodes bit-exact: `crc32` equals the manifest value.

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
- `firmware/aka_walkman/components/aka_codec_vorbis/`: new decoder component (registers itself with `AKA_DECODER`)

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_codec_vorbis`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 004 (console)
- 008 (decoder framework)
- 009 (FLAC)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: File decoders use only GPL-3.0-compatible open source; the closed `esp_audio_codec` and the Helix decoders are not used, because the firmware also links other GPL code that their licences do not allow; Library: Tremor or libvorbis (BSD) and libopus (BSD)
