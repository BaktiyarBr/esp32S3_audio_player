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
- **FR-2**: Selecting a track plays it and queues the rest of the list; long press on select opens a context menu: Play next, Add to queue, Add to playlist, Favourite on/off, Play album.
- **FR-3**: Queue screen lists entries with the current one marked `>`, long press deletes the entry (with a confirm popup).
- **FR-4**: Favourites are stored as paths in `/sdcard/.aka/fav.txt` (one per line, UTF-8); the screen lists them and `fav add|remove <path>` and `fav list` console commands exist.
- **FR-5**: Search screen: encoder rotates through characters (a-z, 0-9, space, backspace, OK), push adds, selecting OK runs `lib search`; results appear as a list.
- **FR-6**: Playlists are stored as `/sdcard/Playlists/<name>.m3u8` (UTF-8, paths relative to the file). On the device the user can create one (name entered with the search-style character picker, default `Playlist <n>`), add a track from the context menu, remove a track, rename and delete (with a confirm popup). Console: `pl list|create <name>|add <name> <path>|remove <name> <index>|rename <old> <new>|delete <name>`.

## Non-functional requirements
- None

## Edge cases & error handling
- Empty library: screen shows `No music`.
- Tracks without tags: file name shown.

## Out of scope
- Index building (018)

## Affected areas
- `firmware/aka_walkman/components/screens/aka_screen_library/`: new screen module

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_screen_library`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 003 (SD mount)
- 015 (player and session interface)
- 018 (library)
- 022 (UI framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Page size 50
