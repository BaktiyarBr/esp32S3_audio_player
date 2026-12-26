# 006: Audio output engine (I2S, buffers, click-free switching)

**Status:** ready

## Summary
Component `aka_audio` streams PCM from a decoder-side API to the CS43131 over I2S: a PSRAM ring buffer, a high-priority feed task on core 1, sample-rate and bit-depth switching, underrun counting, and click/pop-free start, stop and format change. A built-in tone generator allows checks without files.

## Why
Everything audible goes through this engine. Gapless, DSP, AirPlay and USB audio all push PCM into it.

## User stories
- As a listener, I want continuous clean audio without clicks, so that music is enjoyable.
- As a decoder author, I want one push API, so that I do not touch I2S.

## Functional requirements
- **FR-1**: API: `aka_audio_open(rate, bits, channels)`, `aka_audio_write(const int32_t *frames, n, timeout)` (32-bit left-aligned samples), `aka_audio_flush()`, `aka_audio_close()`, `aka_audio_stats()` (frames_out, underruns, buffered_ms).
- **FR-2**: The ring buffer lives in PSRAM and holds at least 2 s of audio at 192 kHz/32-bit stereo (size set by `CONFIG_AKA_AUDIO_BUFFER_KB`, default 4096). I2S DMA buffers are in internal RAM. The feed task is pinned to core 1 and never blocks on SD, logging or network.
- **FR-3**: Supported rates: 44100, 48000, 88200, 96000, 176400, 192000 Hz at 16, 24 or 32 bits; stereo. I2S role and pins follow `firmware/player_250ohm/player_250ohm.ino` (the DAC provides the clocks if the sketch says so); the engine calls `aka_cs43131_set_format` when the rate changes.
- **FR-4**: Click/pop suppression: on start a fade-in of 10 ms; on stop, pause or a rate/bit-depth change: fade-out 20 ms, mute the DAC, reconfigure, wait 10 ms, unmute and fade-in. The same sequence is exposed as `aka_audio_quiesce()` for power-off.
- **FR-5**: Underruns (buffer empty while playing) are counted, logged once per second as `audio: underruns=<n>`, and playback resumes with a fade-in.
- **FR-6**: Console: `tone <hz> <rate> <bits> <seconds> [l|r|both]` plays a sine at -12 dBFS and ends with `audio: tone done frames=<n> underruns=<n>`; `audio` prints `audio: state=<idle|playing> rate=<n> bits=<n> underruns=<n> buffered_ms=<n>`; `aswitch` plays 1 s each at 44100, 96000, 192000, 48000 Hz and logs `audio: switch <a>-><b> ok`.

## Non-functional requirements
- **NFR-1**: Zero underruns while playing a 192 kHz/24-bit tone for 60 s with the console and logging active.
- **NFR-2**: Frames output over a tone of T seconds are within 1 % of rate × T.

## Edge cases & error handling
- Zero-length write: returns OK, nothing happens.
- Write while closed: returns `ESP_ERR_INVALID_STATE`.
- Rate not supported: `ESP_ERR_INVALID_ARG`, engine keeps its state.

## Out of scope
- File decoding
- Gapless queue (ticket 016)
- DSD (ticket 014)
- EQ and volume curve (ticket 019)

## Affected areas
- `firmware/aka_walkman/components/aka_audio/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_audio: owned by other tickets

## Dependencies
- 001, 004, 005

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Internal sample format is 32-bit left-aligned, stereo only; Tone level -12 dBFS; default hardware volume stays at the DAC's init value
