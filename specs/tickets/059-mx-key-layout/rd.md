# 059: MX key layout: previous, next, play/pause, menu

**Status:** ready

## Summary
The four MX keys get the functions that fit their places: previous and next on top, play/pause and menu below.

## Why
Today the functions follow the numbers in the schematic, which do not match how the keys lie under the fingers: next, menu / play/pause, previous.

## User stories
- As a listener, I want previous on the left and next on the right, so that I find them without looking.

## Functional requirements
Keys as the user sees them, display upright. "First" is the key that `aka_input_ladder_decode` returns as bit 0, "second" bit 1.

| Place | Switch | Ladder, key | Today | New | Key id |
|---|---|---|---|---|---|
| top left | SW3 | 1, first | next | previous | `AKA_KEY_MX2` |
| top right | SW4 | 1, second | menu/back | next | `AKA_KEY_MX3` |
| bottom left | SW1 | 0, first | play/pause | play/pause | `AKA_KEY_MX1` |
| bottom right | SW2 | 0, second | previous | menu/back | `AKA_KEY_MX4` |

- **FR-1**: Each switch must send the events of the key id in the table. The mapping from ladder and key to key id must be one constant table in `aka_input`, used by the engine.
- **FR-2**: The key ids keep their functions: `AKA_KEY_MX1` play/pause, `MX2` previous, `MX3` next, `MX4` menu/back. Long press, double press, repeat and the button lock go with the id. So holding the bottom right key is the lock, and the two top keys repeat while held.
- **FR-3**: The console names `mx1` to `mx4` keep the functions of today.
- **FR-4**: Holding SW1 (bottom left, play/pause) at power-up must still start the recovery app.
- **FR-5**: `docs/features.md` section 6 must show the layout as a table of place, switch, function and hold function. `docs/ota.md` must say which key MX1 is (play/pause, bottom left). Comments in the code that tie `MX1` to `MX4` to a ladder position must be right, and `aka_events.h` must say that the ids stand for functions, not for the switch numbers.

## Non-functional requirements
- None

## Edge cases & error handling
- Both keys of one ladder down (play/pause with menu, previous with next): both are delivered, as today.
- A second key joins and leaves while the first is held: only the key that changed sends an event.
- A failed read of a ladder leaves its two keys as they were.

## Out of scope
- Keys the user can assign in the settings
- New names for the key ids or the console names
- Texts on the display (058)
- SW5 (058)

## Affected areas
- `firmware/aka_walkman/components/aka_input/`: `aka_input_engine.c`, `aka_input_priv.h`, `include/key_map.h`, host tests
- `firmware/aka_walkman/components/aka_core/include/aka_events.h`: comment only
- `firmware/aka_walkman/components/aka_ota/aka_ota_slots.c`: comment only
- `firmware/aka_walkman/main/board_pins.h`: comment only
- `docs/features.md`: section 6 only (ticket 057 changes section 12)
- `docs/ota.md`: the MX1 passages

## Do not touch
- `firmware/aka_walkman/components/screens/`, `firmware/aka_walkman/components/aka_ui/`: owned by 055 to 058; no change is needed there, screens see key ids
- `aka_input_ladder_decode` and its limits: the electrical part is right
- `aka_ota_boot.c`: it reads SW1 directly, which keeps its function
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- Every other component than the ones under Affected areas

## Dependencies
- None

## Decisions made
- **Agreed with the user**: top left previous, top right next, bottom left play/pause, bottom right menu; hold functions go with the key's function
- **Agreed with the user**: the places come from the user's own test of the board, and match the switch positions in `aka_walkman.kicad_pcb` turned 90 degrees to the left
- **Decided by the ticket writer**: the mapping is done where the ladders become key ids, so no screen changes
