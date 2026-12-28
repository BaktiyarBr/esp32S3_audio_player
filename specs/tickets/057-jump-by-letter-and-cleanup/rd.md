# 057: Jump by letter, and removal of the old text look

**Status:** ready

## Summary
Fast knob turns in long alphabetical lists jump from letter to letter. The widgets of the old look go, and the docs describe the new one.

## Why
About three rows are visible, and a library can hold thousands of tracks.

## User stories
- As a listener with 5,000 tracks, I want to reach `Radiohead` in a few seconds.

## Functional requirements
- **FR-1**: In artists, albums, tracks and genres with 12 or more entries, 4 steps within 250 ms must start letter mode: the letter fills the screen in the style of the look, and each step goes to the next or previous letter that exists. 600 ms without a step, or a push, ends it with that row chosen; the push does not open the row.
- **FR-2**: `aka_library` must find the next and previous letter without reading the pages between. Accents count as the base letter, digits and signs as `#`.
- **FR-3**: Old widgets of `aka_ui` that nothing uses (header, status bar, old list drawing, 8 x 8 icons) and their tests and pictures must be removed.
- **FR-4**: `docs/features.md` section 12 must describe the two looks and their settings in place of the ASCII layouts; `docs/api.md` must describe `aka_look.h` with one example.

## Non-functional requirements
- **NFR-1**: A letter step with 5,000 tracks takes at most 100 ms.

## Edge cases & error handling
- Folders, queue, playlists and results have no letter mode.
- At the first or last letter: stays.

## Out of scope
- Removing the 6x8 and 4x6 fonts: the recovery app and the console use them

## Affected areas
- `firmware/aka_walkman/components/aka_library/`, `firmware/aka_walkman/components/screens/aka_screen_library/`: letter mode and its query, host tests
- `firmware/aka_walkman/components/aka_ui/`: removals
- `docs/features.md`, `docs/api.md`, `README.md`

## Do not touch
- `design/lcd/`: the reference design; read and run it, do not change it
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- Every other component than the ones under Affected areas: owned by other tickets

## Dependencies
- 055, 056

## Decisions made
- **Agreed with the user**: Two looks ship: Cassette (default) and Loud type, chosen in Settings; the old text look is removed
- **Agreed with the user**: Lists get jump-by-letter (ticket 057)
- **Agreed with the user**: Motion setting: Auto / On / Off; Auto moves only while the backlight is on
- **Agreed with the user**: The mock-up in `design/lcd/` is the design; the Night drive design is not built
- **Decided by the ticket writer**: The limits are named constants, to be tuned by feel
