# 049: Lyrics display (.lrc and embedded)

**Status:** ready

## Summary
Show synchronised lyrics from `.lrc` files next to the track or from embedded USLT/SYLT tags on a Lyrics screen of the player.

## Why
Listed listening feature.

## User stories
- As a listener, I want to read the current line of the lyrics while a song plays.

## Functional requirements
- **FR-1**: Lookup order: embedded SYLT, embedded USLT (unsynced, shown as scrolling text), then `<track name>.lrc` in the same folder (UTF-8 or UTF-16 with BOM); LRC parsing handles `[mm:ss.xx]` and `[mm:ss.xxx]`, multiple time tags per line, `[offset:+-ms]`, `[ar:]`, `[ti:]` and word-level `<mm:ss.xx>` tags (ignored).
- **FR-2**: The Lyrics screen shows the previous line (small font), the current line (large font, marquee if wider than the screen) and the next line (small), updating within 100 ms of the line's time; synced lyrics follow seeks.
- **FR-3**: Unsynced lyrics scroll at a speed fitted to the track length; with none found the screen shows `No lyrics`.
- **FR-4**: Console `lyrics` prints `lyrics: src=<sylt|uslt|lrc|none> lines=<n>`; `ui show lyrics` and the main menu item `Lyrics` open the screen; MX4 goes back. (Holding the encoder on the now-playing screen switches its layout, ticket 023.)

## Non-functional requirements
- None

## Edge cases & error handling
- Out-of-order time tags: sorted.
- Lines longer than 200 characters truncated.

## Out of scope
- Lyrics download

## Affected areas
- `firmware/aka_walkman/components/aka_lyrics/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_lyrics/`: new screen component
- `firmware/aka_walkman/tests/fixtures/lrc/`: small committed test files

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_lyrics`, `aka_screen_lyrics`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 015 (player and session interface)
- 017 (tags and cover)
- 022 (UI framework)
- 023 (now-playing screen)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: The LRC for `test.flac` comes from the fixture pack (ticket 002): one line every 2 s
