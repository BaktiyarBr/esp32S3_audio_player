# 041: Internet radio and HTTP stream player

**Status:** ready

## Summary
A network stream player for HTTP/ICY radio (MP3, AAC, Ogg Vorbis/Opus), a station list on the SD card, ICY metadata, buffering and automatic reconnect. Other network clients reuse the same stream player.

## Why
Listed in the feature set; also the base for the MPD and Snapcast clients.

## User stories
- As a listener, I want to pick a radio station and hear it with the song title.

## Functional requirements
- **FR-1**: Component `aka_stream` opens an HTTP(S) URL (redirects, chunked, ICY `icy-metaint` parsing), buffers at least 5 s of compressed data in PSRAM and feeds the decoders; supported: MP3, AAC (ADTS and LATM), Ogg Vorbis, Opus.
- **FR-2**: Station list: `/sdcard/.aka/stations.m3u` (`#EXTINF:-1,<name>` + URL per entry), console `radio list`, `radio play <n>`, `radio stop`, `radio add <name> <url>`; a Stations screen with favourites reuses the list widget.
- **FR-3**: ICY `StreamTitle` is shown as title; `radio: title=<text>` is logged on change.
- **FR-4**: Network drop: reconnect with back-off (1, 2, 4, 8 s) while the buffer drains; if the buffer empties the player mutes and shows `Buffering`; log `radio: reconnect n=<k>`.
- **FR-5**: HTTPS works with the ESP certificate bundle; certificate errors are reported as `radio: tls error`.

## Non-functional requirements
- **NFR-1**: Start of audio within 4 s after `radio play`.
- **NFR-2**: Memory while streaming at most 3 MB PSRAM and 100 KB internal.

## Edge cases & error handling
- URL not audio: `radio: unsupported`.
- Playlist URLs (m3u/pls) are resolved to the first stream.

## Out of scope
- Podcast feeds (047)
- Station directory search

## Affected areas
- `firmware/aka_walkman/components/aka_stream/`: new component
- `firmware/aka_walkman/tools/icy_server.py`: local test server

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- components/aka_* other than aka_stream: owned by other tickets

## Dependencies
- 035, 036, 010, 011, 012

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Local test server serving fixture MP3 with ICY metadata
