# 021: Input: encoder, keys and buttons

**Status:** ready

## Summary
Component `aka_input` reads the rotary encoder, its push switch, the four Cherry MX keys and the one usable tactile button, debounces them, produces press, release, long, double and repeat events, and implements the button lock.

## Why
All control of the player goes through these inputs.

## User stories
- As a listener, I want responsive keys and a smooth knob.
- As a listener, I want a lock so buttons do not trigger in a pocket.

## Functional requirements
- **FR-1**: Rotation: `PIN_ENC_A`/`PIN_ENC_B` are decoded with a state table (no missed or double steps at 40 detents/s) giving `+1`/`-1` events with acceleration (more than 8 steps/s multiplies by 2, more than 16 by 4, reported in the event). MX keys: two resistor ladders are sampled by ADC every 5 ms; `PIN_KEYS_12_ADC` carries MX1 (SW1, 11 kΩ) and MX2 (SW2, 18 kΩ), `PIN_KEYS_34_ADC` carries MX3 (SW3, 11 kΩ) and MX4 (SW4, 18 kΩ), each with a 10 kΩ pull-up. Voltages as a fraction of the supply: both pressed 0.41, first 0.52, second 0.64, none 1.0; thresholds sit at 0.46, 0.58 and 0.82 and two equal samples in a row are needed. The tactile button is `PIN_BOOT_KEY` with 5 ms debounce. SW6 is the hardware reset and not an input.
- **FR-2**: Key events: `press`, `release`, `long` (held 700 ms), `double` (two presses within 300 ms), `repeat` (every 150 ms after 500 ms for keys mapped to scroll). The encoder push comes from `AKA_EVENT_PWR_KEY_DOWN/UP` (ticket 007 owns the pin; ids are in ticket 001) and gives `push` on release when held under 700 ms, `long` on release when held 700 ms to under 3 s, and nothing at 3 s or more, because that powers the player off. Events are posted as `AKA_EVENT_KEY` with key id and event type.
- **FR-3**: Default key map, compile-time in `key_map.h`: MX1 play/pause, MX2 previous, MX3 next, MX4 menu/back, tactile button (SW5) = source picker; encoder rotate = volume/scroll, encoder push = select. Console names: `mx1`..`mx4`, `src`, `enc`.
- **FR-4**: Lock: holding MX4 for 700 ms toggles the lock (`input: lock=1|0`, `AKA_EVENT_LOCK_CHANGED`); while locked every event except that gesture is dropped (logged as `input: dropped`) and `AKA_EVENT_LOCKED_KEY` is posted so the UI can show a hint. The 3 s power-off hold works while locked.
- **FR-5**: Console: `input log on|off` prints `input: key=<name> evt=<press|release|push|long|double|repeat|rot> val=<n>` for every event; `input inject <key> <evt>` injects an event for tests (works with the lock too).

## Non-functional requirements
- **NFR-1**: Event latency from pin change to posted event is at most 15 ms for the encoder, MX keys and tactile button; the encoder push adds the 32 ms hardware debounce of the LTC2954.

## Edge cases & error handling
- Both encoder pins bounce: no phantom steps (host-tested).
- Two keys pressed at once: both events delivered, also for two keys on the same ladder.
- Key held through lock toggle: events dropped from the moment lock is set.

## Out of scope
- What each key does inside screens (022+)
- Capacitive touch

## Affected areas
- `firmware/aka_walkman/components/aka_input/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_input`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 004 (console)
- 007 (power key and fuel gauge)

## Decisions made
- **Agreed with the user**: Lock is MX4 held; encoder hold 0.7 s = context action, 3 s = power off; Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Long press 700 ms, double 300 ms window, repeat 500/150 ms
