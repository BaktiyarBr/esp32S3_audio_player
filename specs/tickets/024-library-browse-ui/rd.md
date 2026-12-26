# 024: Library browse, queue and favourites screens

**Status:** ready

## Summary
Screens to browse the library by folder, artist, album, genre and track, to search, to view and edit the queue, and to mark favourites.

## Why
Without browsing screens a large library cannot be used.

## User stories
- As a listener, I want to find an album and play it.
- As a listener, I want favourites and a visible queue.

## Functional requirements
- **FR-1**: Library menu (`ALBUMS    3/42` style header with item counter): Folders, Artists, Albums, Genres, Tracks, Playlists, Favourites, Search; select opens the list, back returns; lists load pages of 50 from `aka_library` and scroll through all results.
- **FR-2**: Selecting a track plays it and queues the rest of the list; long press on select opens a context menu: Play next, Add to queue, Favourite on/off, Play album.
- **FR-3**: Queue screen lists entries with the current one marked `>`, long press deletes the entry (with a confirm popup).
- **FR-4**: Favourites are stored as paths in `/sdcard/.aka/fav.txt` (one per line, UTF-8); the screen lists them and `fav add|remove <path>` console commands exist.
- **FR-5**: Search screen: encoder rotates through characters (a-z, 0-9, space, backspace, OK), push adds, selecting OK runs `lib search`; results appear as a list.

## Non-functional requirements
- None

## Edge cases & error handling
- Empty library: screen shows `No music`.
- Tracks without tags: file name shown.

## Out of scope
- Index building (018)

## Affected areas
- `firmware/aka_walkman/components/aka_screens/library/`: new screen module

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_screens: owned by other tickets

## Dependencies
- 018, 022, 015

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Page size 50
