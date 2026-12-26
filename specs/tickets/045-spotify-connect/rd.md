# 045: Spotify Connect receiver (optional)

**Status:** ready

## Summary
Optional build flag: the player appears in the Spotify app as a Connect device (Premium accounts) using the open-source `cspot` approach, with login through the Spotify app over the local network.

## Why
Listed in the extended features; heavy, so it is optional.

## User stories
- As a Spotify Premium user, I want to cast to the player from the Spotify app.

## Functional requirements
- **FR-1**: Behind `CONFIG_AKA_SPOTIFY` (default off). Mode `netclient:spotify` advertises `_spotify-connect._tcp` over mDNS with the device name; login uses the Spotify app's zeroconf flow (no password typed on the player); credentials (reusable blob) are stored in NVS and never logged.
- **FR-2**: Audio (Ogg Vorbis 96/160/320 kbit/s as offered) is fetched and decoded by the Vorbis decoder (ticket 012) and played through `aka_audio`; volume, play/pause, next and seek from the app work, and title, artist, album and cover are published through the session interface (ticket 015) and appear on the display.
- **FR-3**: Uses at most 3 MB of PSRAM (on top of the fixed audio ring buffer) and 150 KB of internal RAM; with the flag off nothing of it is compiled.
- **FR-4**: A short disclaimer is kept in `docs/spotify.md`: it needs a Premium account, is unofficial, and may stop working when Spotify changes its protocol.

## Non-functional requirements
- **NFR-1**: At most 3 underruns in 10 minutes.

## Edge cases & error handling
- Account without Premium: `spotify: premium required`.
- Credentials revoked: login state cleared, device remains visible.

## Out of scope
- Offline downloads
- Spotify Free

## Affected areas
- `firmware/aka_walkman/components/aka_spotify/`: new component
- `docs/spotify.md`: notes and disclaimer

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_spotify`: owned by other tickets

## Dependencies
- 012 (Vorbis/Opus)
- 015 (player and session interface)
- 017 (tags and cover)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Optional build flag, off by default; The user must supply a Premium account for the real test
