# 013: WavPack, APE and WMA decoders

**Status:** ready

## Summary
WavPack (lossless, and hybrid correction ignored), Monkey's Audio (APE) at compression levels up to `high`, and WMA v2 stereo (best effort).

## Why
Local playback needs these formats. Completes the lossless/lossy format list in `docs/features.md` section 2.

## User stories
- As a listener, I want WavPack, files to play correctly, so that my library works.

## Functional requirements
- **FR-1**: The decoder registers with the codec registry (ticket 008) for its file extensions and magic bytes: test/wma_44100.wma.
- **FR-2**: `decode <path>` on each fixture file below prints rate, bits, channels, frames, `rms_l` and `rms_r` in dBFS; rms values are within 0.5 dB of the manifest `rms_dbfs` and `frames` is within 2112 of the manifest frame count.
- **FR-3**: Decoding a 10 s fixture takes at most 50 % of its duration (`decode_ms` <= 5000) with the CPU at 240 MHz and the decoder on core 1.
- **FR-4**: `decode <path> seek <frame>` seeks to the requested frame (to the nearest earlier decodable frame for lossy formats, within one codec frame) and decodes the rest of the file without error, logging `codec: seek req=<f> got=<g>`.
- **FR-5**: Damaged or unsupported input returns an error, logs `codec: error <name>` and never crashes or hangs; a truncated stream decodes up to the truncation and then reports `codec: truncated frames=<n>`.
- **FR-6**: If `test/wv_44100_16.wv` exists in the manifest, WavPack decodes bit-exact (`crc32` equals the manifest). If `test/ape_44100_16.ape` exists, APE decodes bit-exact for levels normal and high; `extra high` and `insane` files may exceed real time and are only required not to crash. If a fixture is under `missing` in the manifest, that check is BLOCKED, not FAIL.
- **FR-7**: The decoders for WavPack and APE are separate sub-components so each can be dropped by a Kconfig flag (`CONFIG_AKA_CODEC_WAVPACK`, `CONFIG_AKA_CODEC_APE`).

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
- `firmware/aka_walkman/components/aka_codec_wavpack/`: new decoder component (registers itself with `AKA_MODULE`)

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_codec_wavpack: owned by other tickets

## Dependencies
- 001, 004, 008

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Decoder library must be licence-compatible with GPL-3.0 (the firmware is GPL-3.0 because of the AirPlay reuse); Espressif `esp_audio_codec` (closed binary, Espressif chips only) is acceptable under the AirPlay reference's licence exception
