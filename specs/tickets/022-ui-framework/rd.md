# 022: UI framework and widgets

**Status:** ready

## Summary
Component `aka_ui` provides the screen stack, event routing, status bar, 8×8 icon set, list/menu widget, marquee text, toasts and popups for the 84×48 display, following `docs/features.md` section 12.

## Why
All screens share one look and one navigation model.

## User stories
- As a listener, I want consistent screens and navigation.
- As a UI developer, I want ready widgets.

## Functional requirements
- **FR-1**: `AKA_SCREEN(name, ops)` registers a screen with `on_enter`, `on_leave`, `on_event`, `draw`; the UI keeps a stack (push, pop, replace); the top screen gets key events; `ui show <name>`, `ui back`, `ui key <name> <evt>` and `ui toast <text>` are console commands.
- **FR-2**: Layout: 14×6 grid with the 6×8 font and a 21×8 grid with the 4×6 font; header row inverted; selection row inverted; status bar (top row) shows source icon, Wi-Fi/BLE/SD/USB icons when active and battery percentage.
- **FR-3**: Icon set (8×8): play, pause, battery (empty to full and charging), Bluetooth, Wi-Fi, SD, USB, repeat, shuffle, lock, speaker, folder, note.
- **FR-4**: List widget: item array, scrolling with the encoder, 1 px scrollbar on the right edge, selected row inverted, selection wraps off (stops at ends).
- **FR-5**: Marquee: text wider than its box scrolls 1 px per 100 ms after a 1 s pause at the start and restarts after a 1 s pause at the end.
- **FR-6**: Toast (2 s) and modal popup (waits for select/back). Redraw happens only when something changed and takes at most 20 ms including flush.
- **FR-7**: A `screens/demo` screen shows list, icons, marquee and header for testing; golden dumps `tests/golden/ui_demo_*.txt` are committed.
- **FR-8**: `AKA_MENU_ITEM(title, screen, order)` adds an entry to the main menu screen (`ui show menu`, opened by MX4 from the now-playing screen), so later tickets add entries without editing this component.
- **FR-9**: `aka_ui_status_set(icon, on)` lets any component show or hide a status bar icon.

## Non-functional requirements
- **NFR-1**: UI task runs on core 0 at low priority and never delays audio.

## Edge cases & error handling
- Event on an empty list: ignored.
- Draw overrun beyond 20 ms: logged `ui: slow draw ms=<n>`.

## Out of scope
- Real screens (023-026)
- Touch

## Affected areas
- `firmware/aka_walkman/components/aka_ui/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_ui`: owned by other tickets

## Dependencies
- 006 (audio engine and its hooks)
- 007 (power key and fuel gauge)
- 020 (LCD)
- 021 (input)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Marquee timings as above; Golden files use the `lcd dump` format
