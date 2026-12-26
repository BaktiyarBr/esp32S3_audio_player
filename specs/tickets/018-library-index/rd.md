# 018: Library index and search

**Status:** ready

## Summary
Component `aka_library` scans the SD card for audio files, reads their tags, stores a compact index on the card, and answers browse and search queries (artists, albums, genres, tracks, folders) fast, even for 20 000 tracks.

## Why
Browsing a large collection needs an index; scanning on every boot would take minutes.

## User stories
- As a listener, I want to browse by artist, album and genre and search my music.

## Functional requirements
- **FR-1**: `lib scan` walks `/sdcard` for supported extensions, reads tags (ticket 017), and writes the index to `/sdcard/.aka/library.idx` (binary, versioned, string pool). Scan runs in a background task at low priority and logs `lib: scan done tracks=<n> albums=<n> artists=<n> scan_ms=<n>`.
- **FR-2**: Incremental rescan: unchanged files (same size and modification time) are not re-read; removed files are dropped. `lib scan` on an unchanged card of 500 tracks finishes in under 5 s.
- **FR-3**: At boot the index is loaded into PSRAM (at most 4 MB for 20 000 tracks) in under 1 s and `lib: loaded tracks=<n>` is logged; if the index is missing or version mismatched, a background scan starts.
- **FR-4**: Queries (API and console): `lib artists`, `lib albums [artist]`, `lib tracks <album-id>`, `lib genres`, `lib folder <path>`, `lib search <text>` (case-insensitive substring over title, artist and album, Unicode folding for Latin letters), `lib stats`, `lib clear` (deletes the index); lists return at most 50 results per call with an offset, each query logging `lib: query=<name> results=<n> ms=<n>`.
- **FR-5**: Sorting: artists and albums sorted case-insensitively ignoring a leading `The `; tracks sorted by disc, track number, then title.
- **FR-6**: Scan speed at least 20 files per second on first scan.

## Non-functional requirements
- **NFR-1**: Any query returns in under 50 ms for 20 000 tracks.
- **NFR-2**: Index for 20 000 tracks takes at most 4 MB of PSRAM.

## Edge cases & error handling
- Card removed during scan: scan aborts with `lib: scan aborted`, index file is not left half-written (written to a temp name and renamed).
- Files without tags: title from the file name, artist `Unknown`.
- Index file corrupt (bad CRC): ignored, rescan.

## Out of scope
- UI (024)
- Playlists storage
- Cover thumbnails cache

## Affected areas
- `firmware/aka_walkman/components/aka_library/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_library`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 017 (tags and cover)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Index file `/sdcard/.aka/library.idx`; Result page size 50
