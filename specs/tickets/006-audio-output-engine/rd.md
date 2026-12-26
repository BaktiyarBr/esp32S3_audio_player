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
- **FR-1**: API: `aka_audio_open(rate, bits, channels, flags)` (flag `AKA_AUDIO_BITPERFECT` skips the processing hook and software fades and uses only the DAC mute; DoP needs it), `aka_audio_write(const int32_t *frames, n, timeout)` (32-bit left-aligned samples), `aka_audio_flush()`, `aka_audio_close()`, `aka_audio_stats()` (frames_out, underruns, buffered_ms).
- **FR-2**: The ring buffer lives in PSRAM, is allocated once at boot and never freed, and holds at least 2 s of audio at 192 kHz/32-bit stereo (size set by `CONFIG_AKA_AUDIO_BUFFER_KB`, default 4096). I2S DMA buffers are in internal RAM. The feed task is pinned to core 1 and never blocks on SD, logging or network. At init it logs `audio: ring_kb=<n> psram=1 feed core=1`.
- **FR-3**: Supported rates: 44100, 48000, 88200, 96000, 176400, 192000 Hz at 16, 24 or 32 bits, and 352800 Hz at 24 bits with 24-bit slots (32-bit slots would exceed the I2S slave clock limit); stereo. The DAC is clock master and the ESP32-S3 is I2S slave, as in `firmware/player_250ohm/player_250ohm.ino`; the engine calls `aka_cs43131_set_format` when the rate changes.
- **FR-4**: Click/pop suppression: on start a fade-in of 10 ms; on stop, pause or a rate/bit-depth change: fade-out 20 ms, mute the DAC, reconfigure, wait 10 ms, unmute and fade-in. The same sequence is exposed as `aka_audio_quiesce()` for power-off.
- **FR-5**: Underruns (buffer empty while playing) are counted, logged once per second as `audio: underruns=<n>`, and playback resumes with a fade-in.
- **FR-6**: Console: `tone <hz> <rate> <bits> <seconds> [l|r|both]` starts a sine at -12 dBFS in the background, returns `OK` at once, and at the end logs `audio: tone done frames=<n> underruns=<n>`; `audio` prints `audio: state=<idle|playing> rate=<n> bits=<n> underruns=<n> buffered_ms=<n>`; `aswitch` plays 1 s each at 44100, 96000, 192000, 48000 Hz and logs `audio: switch <a>-><b> ok`.
- **FR-7**: Processing hook: `aka_audio_set_process(fn, ctx)` runs one function on each block in the feed task after the ring buffer and before output (used by ticket 019); with none set, samples pass unchanged.
- **FR-8**: Taps: `aka_audio_add_tap(fn, ctx)` / `aka_audio_remove_tap()` hand a read-only copy of each output block to at most 4 listeners. With `CONFIG_AKA_AUDIO_TAP=y` (default n) a built-in tap logs `audio: tap_crc32=<hex> frames=<n>` when playback stops, covering all frames since playback started, fades excluded.
- **FR-9**: Output sink: `aka_audio_set_sink(const aka_audio_sink_t *)` replaces the I2S output with another one (`open`, `write`, `close`); `NULL` restores I2S.
- **FR-10**: While playing, the engine holds an `esp_pm` CPU-max and no-light-sleep lock and releases both when idle.
- **FR-11**: `aka_audio_restart()` reinitialises the DAC and I2S and continues from the ring buffer; the engine posts `AKA_EVENT_AUDIO_FAULT` when the DAC clock stops for 200 ms or underruns exceed 50 in 1 s.
- **FR-12**: A shutdown handler (`AKA_SHUTDOWN`, priority 100) runs `aka_audio_quiesce()`.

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
- DSD packing (ticket 014)
- EQ and volume curve (ticket 019)

## Affected areas
- `firmware/aka_walkman/components/aka_audio/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_audio`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 004 (console)
- 005 (DAC driver)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Internal sample format is 32-bit left-aligned, stereo only; Tone level -12 dBFS; default hardware volume stays at the DAC's init value
