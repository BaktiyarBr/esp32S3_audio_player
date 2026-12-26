# 042: Squeezelite / Lyrion Music Server client

**Status:** ready

## Summary
Run the `squeezelite-esp32` style player core (SlimProto) so the player appears in a Lyrion Music Server (LMS) as a player and plays its streams (FLAC, MP3, AAC, Ogg, PCM).

## Why
Network client choice from the feature list; one network client runs at a time in `netclient:<name>` mode.

## User stories
- As a home-audio user, I want the player to work with my Squeezelite setup.

## Functional requirements
- **FR-1**: Mode `netclient:lyrion` starts the client; it discovers the server by mDNS or from setting `lyrion_server` (host:port) and logs `lyrion: connected server=<addr>`.
- **FR-2**: Audio is decoded and fed to `aka_audio` at the stream's rate and bit depth; control messages (play, pause, stop, volume) from the server are honoured and the player's volume and play/pause keys are reported back. Title and state are published through the session interface (ticket 015).
- **FR-3**: Consecutive tracks of a playlist play without a gap; the log prints `lyrion: stats underruns=<n>` every 60 s; at most 3 underruns in 10 minutes.
- **FR-4**: Server loss: stop with `lyrion: server lost`, reconnect attempts every 10 s.
- **FR-5**: The client is behind `CONFIG_AKA_NET_LYRION` and uses at most 2 MB of PSRAM (on top of the fixed audio ring buffer) and 100 KB of internal RAM.

## Non-functional requirements
- **NFR-1**: Idle CPU use of the client below 10 % of one core.

## Edge cases & error handling
- Unknown codec: `lyrion: unsupported codec`.
- Server address missing: `ERR no server` with the setting name.

## Out of scope
- Other network clients
- Library browsing on the server beyond what the protocol needs for playback

## Affected areas
- `firmware/aka_walkman/components/aka_lyrion/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_lyrion`: owned by other tickets

## Dependencies
- 009 (FLAC)
- 010 (MP3)
- 011 (AAC/ALAC)
- 012 (Vorbis/Opus)
- 015 (player and session interface)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: A server is not available on this machine; checks use `AKA_TEST_LMS` (address of the user's server) and are BLOCKED if unset; protocol parsing is host-tested with recorded packets in `tests/host/fixtures/`; Reuse of the upstream open-source implementation is allowed if GPL-3.0 compatible; licences recorded in THIRD-PARTY-NOTICES
