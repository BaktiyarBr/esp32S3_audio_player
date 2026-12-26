# 044: MPD client mode

**Status:** ready

## Summary
Connect to a Music Player Daemon on the home network: browse and search its library, control its queue, and play its HTTP stream output on the player.

## Why
Lets the player act as a remote speaker and browser for a home music server.

## User stories
- As a home-server user, I want to browse my MPD library on the player and hear the music.

## Functional requirements
- **FR-1**: Mode `netclient:mpd` connects to the MPD protocol (TCP 6600, setting `mpd_server`, optional password): `lib`-style listing of artists, albums and tracks (`list`, `find`, `search`), queue operations (`add`, `clear`, `playid`, `pause`, `next`, `previous`, `seek`) and status (`status`, `currentsong`) with idle notifications.
- **FR-2**: Audio comes from MPD's HTTP stream output (URL setting `mpd_stream`, e.g. `http://server:8000/mpd.flac`) played by the stream player (ticket 041); starting and stopping playback of MPD starts and stops the player.
- **FR-3**: A `MPD` screen (list widget of ticket 022) browses artists, albums and tracks and starts playback; through the session interface (ticket 015) the now-playing screen shows MPD's current song and elapsed time.
- **FR-4**: Protocol parsing is robust: `ACK [error@...]` responses are reported as `mpd: error <text>`; connection loss reconnects every 10 s.

## Non-functional requirements
- **NFR-1**: Browse list of 50 entries returns within 1 s on a local network.

## Edge cases & error handling
- Unicode and quotes in names escaped according to the protocol.
- Large result lists are paged in groups of 50.

## Out of scope
- Running MPD on the player

## Affected areas
- `firmware/aka_walkman/components/aka_mpd/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_mpd/`: new screen component
- `firmware/aka_walkman/tools/fake_mpd.py`: test server

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_mpd`, `aka_screen_mpd`: owned by other tickets

## Dependencies
- 015 (player and session interface)
- 022 (UI framework)
- 023 (now-playing screen)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)
- 041 (HTTP source)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: A real MPD is optional; tests use `tools/fake_mpd.py`, a small server written by this ticket, and `AKA_TEST_MPD` for a real one
