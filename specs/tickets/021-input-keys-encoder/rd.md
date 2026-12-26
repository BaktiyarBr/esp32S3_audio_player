# 021: Input: encoder, keys and buttons

**Status:** ready

## Summary
Component `aka_input` reads the rotary encoder with push switch, the four Cherry MX keys and two tactile buttons, debounces them, produces press, release, long, double and repeat events, and implements the button lock.

## Why
All control of the player goes through these inputs.

## User stories
- As a listener, I want responsive keys and a smooth knob.
- As a listener, I want a lock so buttons do not trigger in a pocket.

## Functional requirements
- **FR-1**: Pins come from `board_pins.h`; debounce 5 ms; encoder decoded with a state table (no missed or double steps at 40 detents/s) giving `+1`/`-1` events with acceleration (more than 8 steps/s multiplies by 2, more than 16 by 4, reported in the event).
- **FR-2**: Key events: `press`, `release`, `long` (held 700 ms), `double` (two presses within 300 ms), `repeat` (every 150 ms after 500 ms for the keys mapped to volume/scroll). Events are posted as `AKA_EVENT_KEY` with key id and event type.
- **FR-3**: Default key map, compile-time in `key_map.h`: MX1 play/pause, MX2 previous, MX3 next, MX4 menu/back, tactile A = source, tactile B = lock; encoder rotate = volume/scroll, encoder push = select. The sketch's SW1-SW4 meaning (pause/pause/next/next) is replaced by this map.
- **FR-4**: Lock: long press on tactile B toggles lock (`input: lock=1|0`); while locked every event except the unlock gesture is dropped and `AKA_EVENT_LOCKED_KEY` is posted so the UI can show a hint.
- **FR-5**: Console: `input log on|off` prints `input: key=<name> evt=<press|release|long|double|repeat|rot> val=<n>` for every event; `input inject <key> <evt>` injects an event for tests (works with the lock too).

## Non-functional requirements
- **NFR-1**: Event latency from pin change to posted event at most 15 ms.

## Edge cases & error handling
- Both encoder pins bounce: no phantom steps (host-tested).
- Two keys pressed at once: both events delivered.
- Key held through lock toggle: events dropped from the moment lock is set.

## Out of scope
- What each key does inside screens (022+)
- Capacitive touch

## Affected areas
- `firmware/aka_walkman/components/aka_input/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_input: owned by other tickets

## Dependencies
- 001, 004

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Long press 700 ms, double 300 ms window, repeat 500/150 ms
