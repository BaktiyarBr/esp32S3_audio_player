# 023: Now playing screen

**Status:** ready

## Summary
The main screen: format and battery line, title, artist, progress bar, times, control line and volume, in a text layout and a dense layout with a dithered cover thumbnail, switchable with a long press.

## Why
This is what the user looks at most.

## User stories
- As a listener, I want to see what plays and how far along it is.

## Functional requirements
- **FR-1**: Text layout (14×6 grid) rows: `FLAC 24/96 76%` (format, bit depth/rate in kHz, battery; if longer than 14 characters the battery is dropped), title (marquee), artist (marquee), progress bar `[=====>-----] `, times `1:32      2:29`, controls `|<  ||  >| V42` (pause icon toggles with state; at volume 100 the text is `VMAX` without the space before it). All data comes from the active session (ticket 015), so network sources show here without changes.
- **FR-2**: Dense layout (21×8 grid, 4×6 font): 32×32 cover thumbnail on the left (ticket 017) and title, artist, album, format, battery to the right, bar and times below.
- **FR-3**: Encoder rotates volume (via ticket 019), push = play/pause, MX2/MX3 = previous/next, holding the encoder 0.7 s toggles the layout; the layout is kept in RAM until ticket 025 stores it. Commands go to the active session. The position updates once per second and immediately on events.
- **FR-4**: Format badge is built from the file: `FLAC`, `MP3`, `AAC`, `ALAC`, `OPUS`, `DSD64`, and `24/96`-style bits/rate; unknown tags show the file name as the title.
- **FR-5**: When nothing plays the screen shows `No track` and the queue length.

## Non-functional requirements
- None

## Edge cases & error handling
- Title with non-Latin letters: shown with the font subsets; missing glyph = box.
- Track change: screen refreshes within 200 ms.

## Out of scope
- Library UI (024)

## Affected areas
- `firmware/aka_walkman/components/screens/aka_screen_now_playing/`: new screen module

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_screen_now_playing`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 009 (FLAC)
- 015 (player and session interface)
- 017 (tags and cover)
- 019 (DSP and volume)
- 022 (UI framework)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Screens live in `components/screens/aka_screen_<name>/` so tickets 024-026 do not conflict
