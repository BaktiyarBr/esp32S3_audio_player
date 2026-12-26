# 038: AirPlay receiver (iPhone audio sink over Wi-Fi)

**Status:** ready

## Summary
Integrate the GPL-3.0 project `rbouteiller/airplay-esp32` as a component so the player shows up in iPhone Control Center as an AirPlay speaker, plays the received stream through the CS43131 and shows track metadata.

## Why
This is the planned way for an iPhone to use the player as an audio sink, since the ESP32-S3 has no Classic Bluetooth.

## User stories
- As an iPhone user, I want to pick the player as an AirPlay speaker and hear any app through it.

## Functional requirements
- **FR-1**: The upstream project is added at a pinned commit (git submodule or IDF component manager, recorded in `docs/airplay.md` with the licence terms) and adapted to build inside this ESP-IDF v6.1 project as component `aka_airplay`, without PlatformIO; its licence files and THIRD-PARTY-NOTICES are kept and the repository root gets a GPL-3.0 `LICENSE` and a note in `README.md` that the firmware is GPL-3.0.
- **FR-2**: Mode `airplay` (ticket 035) starts the receiver on Wi-Fi (ticket 036): the device is advertised over mDNS (`_airplay._tcp`, `_raop._tcp`) with the name from setting `device_name` (default `aka_walkman`) and appears on an iPhone in Control Center.
- **FR-3**: Received audio goes into `aka_audio` at 44.1 kHz/16-bit. ALAC and AAC-LC are decoded with the decoders of ticket 011 instead of the closed `esp_audio_codec` that upstream uses, so the GPL firmware has no closed parts. With setting `airplay_48k=on` a 44.1 to 48 kHz sinc resampler is applied; the engine switches rate click-free when the rate changes.
- **FR-4**: Metadata and artwork from AirPlay (title, artist, album, cover JPEG) are published through the session interface of ticket 015, so the now-playing screen shows them (cover dithered with ticket 017's functions); the iPhone's volume slider changes the player volume (mapped through `aka_dsp`), and the player's play/pause and next/previous keys send remote commands back where upstream supports them.
- **FR-5**: Leaving the mode (or a new stream from another sender) stops the receiver cleanly; it uses at most 4 MB of PSRAM (on top of the fixed audio ring buffer) and 150 KB of internal RAM while it runs, and everything is freed on leaving.
- **FR-6**: Streaming for 10 minutes on a decent Wi-Fi link produces at most 3 underruns; the log prints `airplay: stats underruns=<n> buffer_ms=<n>`.

## Non-functional requirements
- **NFR-1**: Start of audio within 3 s after pressing play on the iPhone.

## Edge cases & error handling
- Wi-Fi lost during playback: pause, `airplay: network lost`, resume when the network returns.
- Two senders at once: the later one takes over, the first is told to stop.
- Unsupported codec or encryption: `airplay: unsupported`, no crash.

## Out of scope
- Multi-room (039)
- AirPlay 1-only fallback beyond what upstream provides
- Video

## Affected areas
- `firmware/aka_walkman/components/aka_airplay/`: new component
- `docs/airplay.md`: pinned commit, licence, build notes
- `LICENSE`: GPL-3.0 text
- `README.md`: one licence note

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_airplay`: owned by other tickets

## Dependencies
- 006 (audio engine and its hooks)
- 011 (AAC/ALAC)
- 015 (player and session interface)
- 017 (tags and cover)
- 019 (DSP and volume)
- 023 (now-playing screen)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`; Reuse the GPL-3.0 airplay-esp32 component; the firmware becomes GPL-3.0
- **Decided by the ticket writer**: Upstream uses ESP-IDF v6.1+ too, so no IDF change is expected; upstream codec calls are replaced by ticket 011 decoders; Defaults: name `aka_walkman`, resampler off
