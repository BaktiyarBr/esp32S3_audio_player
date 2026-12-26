# 041: Internet radio and HTTP stream player

**Status:** ready

## Summary
A network stream player for HTTP/ICY radio (MP3, AAC, Ogg Vorbis/Opus), a station list on the SD card, ICY metadata, buffering and automatic reconnect. Other network clients reuse the same stream player.

## Why
Listed in the feature set; its HTTP source is also used by DLNA (040) and MPD (044).

## User stories
- As a listener, I want to pick a radio station and hear it with the song title.

## Functional requirements
- **FR-1**: Component `aka_stream` provides `aka_src_http_open(url)`, an `aka_src_t` byte source (ticket 008) for HTTP(S) URLs (redirects, chunked, ICY `icy-metaint` parsing) that buffers at least 5 s of compressed data in PSRAM, and plays it with `aka_player_play_src` (ticket 015); supported: MP3, AAC (ADTS), Ogg Vorbis, Opus, FLAC.
- **FR-2**: Station list: `/sdcard/.aka/stations.m3u` (`#EXTINF:-1,<name>` + URL per entry), console `radio list`, `radio play <n>`, `radio stop`, `radio add <name> <url>`; a Stations screen with favourites reuses the list widget.
- **FR-3**: ICY `StreamTitle` is published as the session title; `radio: title=<text>` is logged on change.
- **FR-4**: Network drop: reconnect with back-off (1, 2, 4, 8 s) while the buffer drains; if the buffer empties the player mutes and shows `Buffering`; log `radio: reconnect n=<k>`.
- **FR-5**: HTTPS works with the ESP certificate bundle; certificate errors are reported as `radio: tls error`.

## Non-functional requirements
- **NFR-1**: Start of audio within 4 s after `radio play`.
- **NFR-2**: Memory while streaming is at most 3 MB PSRAM (on top of the fixed audio ring buffer) and 100 KB internal.

## Edge cases & error handling
- URL not audio: `radio: unsupported`.
- Playlist URLs (m3u/pls) are resolved to the first stream.

## Out of scope
- Podcast feeds
- Station directory search

## Affected areas
- `firmware/aka_walkman/components/aka_stream/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_stations/`: new screen component
- `firmware/aka_walkman/tools/icy_server.py`: local test server

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_screen_stations`, `aka_stream`: owned by other tickets

## Dependencies
- 008 (decoder framework)
- 010 (MP3)
- 011 (AAC/ALAC)
- 012 (Vorbis/Opus)
- 015 (player and session interface)
- 022 (UI framework)
- 035 (mode manager)
- 036 (Wi-Fi)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Local test server serving fixture MP3 with ICY metadata
