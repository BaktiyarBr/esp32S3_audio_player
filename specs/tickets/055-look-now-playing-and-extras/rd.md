# 055: Now playing, visualizer and system pictures in both looks

**Status:** ready

## Summary
The main screen, the track card, the volume picture, the visualizer, and the pictures that appear on their own: start-up, charging, update progress, errors, battery warning, sources.

## Why
The part of the design that is seen most and moves.

## User stories
- As a listener, I want turning reels, or a title that moves with the music.

## Functional requirements
- **FR-1**: Now playing must draw as `now` in `design/lcd/looks.js` for both looks, with the data of the active session.
- **FR-2**: Holding the knob must open and close the track card (`card`): cover, title, artist, album, format, battery. It replaces the old dense layout.
- **FR-3**: Turning the knob on now playing must show `volume` until 1.3 s after the last step. The volume steps and their limit stay.
- **FR-4**: Reels and letters must move at about 15 pictures a second only while playing and `aka_ui_may_move()` is true; otherwise the screen is drawn once a second and no audio analysis runs for it.
- **FR-5**: The visualizer must draw as `meter`: needles in Cassette, bars in Loud type; a knob push still switches between the two. It always moves.
- **FR-6**: Splash, charging, update progress, errors (`E01` `No card`, `E02` `DAC fault`, `E03` `Update failed`), battery warning, lock notice and source picker (`On`, `Off`, `N/A`) must use the kit. When they open and close stays as it is.
- **FR-7**: The turning spokes, the size of the tape packs and the needles must come from constant tables, not from `sin`, `cos` or `sqrt` while drawing. Spokes repeat every sixth of a turn: at least 24 steps for that sixth; needles at least 64 steps over their swing.

## Non-functional requirements
- **NFR-1**: No underruns with FLAC 24/96 while the screen moves, and no `ui: slow draw`.

## Edge cases & error handling
- Radio: `LIVE`, no progress.
- No cover: the `Library` icon. No tags: the file name.
- Nothing to play: notice `No track` with the queue length.
- Times from one hour on: `1:02:03`.

## Out of scope
- Other screens (056)
- Source or Bluetooth icon on now playing in Loud type: no room

## Affected areas
- `firmware/aka_walkman/components/screens/aka_screen_now_playing/`, `firmware/aka_walkman/components/screens/aka_screen_extra/`: drawing, the band levels as a small public header, host tests
- `firmware/aka_walkman/tools/compare_cover.py`: the new place of the cover
- `firmware/aka_walkman/tests/golden/`: new pictures; `now_text.txt` and `now_dense.txt` go

## Do not touch
- `design/lcd/`: the reference design; read and run it, do not change it
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- Every other component than the ones under Affected areas: owned by other tickets

## Dependencies
- 054

## Decisions made
- **Agreed with the user**: Two looks ship: Cassette (default) and Loud type, chosen in Settings; the old text look is removed
- **Agreed with the user**: Lists get jump-by-letter (ticket 057)
- **Agreed with the user**: Motion setting: Auto / On / Off; Auto moves only while the backlight is on
- **Agreed with the user**: The mock-up in `design/lcd/` is the design; the Night drive design is not built
- **Agreed with the user**: Reel positions are worked out beforehand, in plain C, no assembly
- **Decided by the ticket writer**: Letters take the 12 bands in turn
- **Decided by the ticket writer**: Battery percentage only on the card
