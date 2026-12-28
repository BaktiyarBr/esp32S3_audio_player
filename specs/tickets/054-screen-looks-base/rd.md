# 054: Screen looks: type, drawing kit, settings, menu

**Status:** ready

## Summary
The base of the new design: the stretch type, a kit that draws every kind of screen in the Cassette or the Loud type look, the settings `Look` and `Motion`, and the main menu, settings, toasts and popups on the kit.

## Why
About 40 screens follow. If a screen only says what it shows, each look is drawn once.

## User stories
- As a listener, I want to choose between Cassette and Loud type in the settings.
- As a UI developer, I want to hand over rows and not pixels.

## Functional requirements
- **FR-1**: `aka_lcd` must offer the bold, mini and stretch type and the shapes (box, disc, line, shade, clip area) of `design/lcd/lcd.js` and `fonts.js` in a new public header `aka_lcd_type.h`. Text is shown in capitals; accented Latin and Cyrillic work as in `fonts.js`; other characters show as a box.
- **FR-2**: `aka_ui` must offer `aka_look.h`: `aka_look()`, `aka_look_set()`, `aka_ui_may_move()`, `aka_look_rows` (names, or labels with values, from a callback), `aka_look_notice(icon, title, text)`, `aka_look_confirm(title, text)`, `aka_look_progress(title, hint, percent)`, `aka_look_picker(text, letters, selected)`, `aka_look_toast(text)`, `aka_look_poster(x, y, width, height, text)` and the 21 x 21 icons. Both looks must draw them as `design/lcd/looks.js` does.
- **FR-3**: Main menu, settings, about, factory reset, toasts and popups must use the kit. The Cassette menu needs an icon per entry: draw the missing ones (phone, spoken, MPD, DLNA, profiles) in the same style; an unknown screen gets `Info`.
- **FR-4**: Setting `look` (0 Cassette, 1 Loud type, default 0) and `motion` (0 Auto, 1 On, 2 Off, default 0) must be the first two rows of the settings, take effect at once and last over a restart.
- **FR-5**: `aka_ui_may_move()` must be true for On, false for Off, and for Auto true while the backlight is on or dimmed; `aka_pm` reports the backlight to `aka_ui`.
- **FR-6**: `aka_ui` must tell screens whether the buttons are locked (`aka_ui_locked()`).

## Non-functional requirements
- **NFR-1**: A frame takes at most 20 ms with flush: `ui: slow draw` does not appear.

## Edge cases & error handling
- Text too long for its place scrolls with the existing marquee.
- An empty list shows a notice.
- A setting out of range reads as the default.

## Out of scope
- Now playing and the other screens (055, 056): they keep the old text until then
- Removing the old widgets (057)

## Affected areas
- `firmware/aka_walkman/components/aka_lcd/`, `firmware/aka_walkman/components/aka_ui/`: new sources, headers and host tests
- `firmware/aka_walkman/components/screens/aka_screen_settings/`, `firmware/aka_walkman/components/aka_settings/aka_str.c`: the settings and their words
- `firmware/aka_walkman/components/aka_pm/`: the one call that reports the backlight
- `firmware/aka_walkman/tests/golden/look/`: pictures from `render.js`

## Do not touch
- `design/lcd/`: the reference design; read and run it, do not change it
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- Every other component than the ones under Affected areas: owned by other tickets

## Dependencies
- 020, 022, 025, 027 (done)

## Decisions made
- **Agreed with the user**: Two looks ship: Cassette (default) and Loud type, chosen in Settings; the old text look is removed
- **Agreed with the user**: Lists get jump-by-letter (ticket 057)
- **Agreed with the user**: Motion setting: Auto / On / Off; Auto moves only while the backlight is on
- **Agreed with the user**: The mock-up in `design/lcd/` is the design; the Night drive design is not built
- **Decided by the ticket writer**: Popups always offer Yes and No
- **Decided by the ticket writer**: The menu goes round at both ends, lists stop
- **Decided by the ticket writer**: While a value is edited it blinks
- **Decided by the ticket writer**: Sliding between rows is wanted, its exact timing is free
