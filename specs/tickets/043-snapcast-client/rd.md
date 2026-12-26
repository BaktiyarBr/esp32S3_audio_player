# 043: Snapcast client

**Status:** ready

## Summary
A Snapcast client that connects to a snapserver, receives PCM/FLAC/Opus chunks with time stamps and plays them synchronised with the server clock.

## Why
Network client choice from the feature list; one network client runs at a time in `netclient:<name>` mode.

## User stories
- As a home-audio user, I want the player to work with my Snapcast setup.

## Functional requirements
- **FR-1**: Mode `netclient:snapcast` starts the client; it discovers the server by mDNS or from setting `snapcast_server` (host:port) and logs `snapcast: connected server=<addr>`.
- **FR-2**: PCM, FLAC and Opus chunks are decoded and fed to `aka_audio` at the stream's rate and bit depth; server volume and mute are honoured, and volume changes on the player are reported back. Snapcast has no transport commands for clients, so play/pause on the player only mutes it locally. Stream name and state are published through the session interface (ticket 015).
- **FR-3**: Playback stays within 10 ms of the server's time stamps, corrected by at most ±200 ppm resampling; the log prints `snapcast: stats underruns=<n>` every 60 s; at most 3 underruns in 10 minutes.
- **FR-4**: Server loss: stop with `snapcast: server lost`, reconnect attempts every 10 s.
- **FR-5**: The client is behind `CONFIG_AKA_NET_SNAPCAST` and uses at most 2 MB of PSRAM (on top of the fixed audio ring buffer) and 100 KB of internal RAM.

## Non-functional requirements
- **NFR-1**: Idle CPU use of the client below 10 % of one core.

## Edge cases & error handling
- Unknown codec: `snapcast: unsupported codec`.
- Server address missing: `ERR no server` with the setting name.

## Out of scope
- Other network clients
- Library browsing on the server beyond what the protocol needs for playback

## Affected areas
- `firmware/aka_walkman/components/aka_snapcast/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_snapcast`: owned by other tickets

## Dependencies
- 009 (FLAC)
- 012 (Vorbis/Opus)
- 015 (player and session interface)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: A server is not available on this machine; checks use `AKA_TEST_SNAP` (address of the user's server) and are BLOCKED if unset; protocol parsing is host-tested with recorded packets in `tests/host/fixtures/`; Reuse of the upstream open-source implementation is allowed if GPL-3.0 compatible; licences recorded in THIRD-PARTY-NOTICES
