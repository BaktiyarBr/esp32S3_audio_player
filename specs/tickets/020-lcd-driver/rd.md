# 020: Nokia 5110 LCD driver

**Status:** ready

## Summary
Component `aka_lcd` drives the PCD8544 84×48 monochrome display over SPI with a 504-byte framebuffer, drawing primitives, two fonts, dirty-rectangle updates, backlight PWM and contrast, and a serial framebuffer dump so the screen can be checked without seeing it.

## Why
The whole UI is drawn on this display; the dump makes screen content testable by workers.

## User stories
- As a listener, I want a crisp readable display.
- As a worker, I want to read the screen over serial.

## Functional requirements
- **FR-1**: Pins and SPI settings come from `board_pins.h` and the old `firmware/player_250ohm/lcd5110.h`; init sequence sets bias, temperature coefficient and contrast; `lcd contrast <0-127>` changes contrast.
- **FR-2**: Framebuffer API: `aka_lcd_clear`, `pixel`, `line`, `rect` (outline/filled), `invert_rect`, `bitmap` (1-bit, any position), `text(x,y,font,str)`; fonts 6×8 (14×6 grid) and 4×6 (21×8 grid), ASCII 32..126 plus Latin-1 accented letters and a Cyrillic basic set, unknown glyphs drawn as a box.
- **FR-3**: `aka_lcd_flush()` sends only changed rows/columns (dirty rectangle); a full-screen flush takes at most 5 ms and an unchanged frame sends nothing.
- **FR-4**: Backlight: `lcd bl <0-100>` sets PWM brightness on the backlight pin (LEDC, 1 kHz or more), default 50. The pin is inverted on this board: IO47 high turns the light off.
- **FR-5**: Console: `lcd test` draws a test pattern, `lcd text <col> <row> <string>` writes with the 6×8 font, `lcd clear`, `lcd flush` (logs `lcd: flush bytes=<n> ms=<t>`), and `lcd dump`: `lcd dump` prints the 84×48 framebuffer as 48 lines of 84 characters (`#` = pixel on, `.` = off) between `lcd: dump begin` and `lcd: dump end`.
- **FR-6**: Display update runs from the caller's task; the driver never blocks longer than the SPI transfer (no waits on other drivers).

## Non-functional requirements
- **NFR-1**: Full flush at most 5 ms; no tearing.

## Edge cases & error handling
- Text beyond the edge is clipped, never wraps into memory.
- SPI failure: log `lcd: spi error` once per second at most.

## Out of scope
- Screens and widgets (022+)

## Affected areas
- `firmware/aka_walkman/components/aka_lcd/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_lcd`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 004 (console)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Font data stored as const arrays in flash; `lcd dump` format as above is the contract for all UI golden tests
