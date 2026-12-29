# 058: Hold MX1 for the source picker, SW5 no longer used

**Status:** ready

## Summary
Holding the play/pause key (`AKA_KEY_MX1`, called MX1 here) for 0.7 s opens the source picker on every screen. The tactile button SW5 loses its function in the firmware.

## Why
SW5 is the BOOT button and was never meant to be a control of the player. It is today the only key for the source picker, and the only way out of USB storage mode on the device itself.

## User stories
- As a listener, I want to change the audio source with the normal keys.
- As the owner, I want SW5 to do nothing in normal use and still serve for flashing.

## Functional requirements
- **FR-1**: `AKA_KEY_LONG` of `AKA_KEY_MX1` must open the screen `sources` from every screen from which SW5 opens it today, USB storage and USB audio included. It opens while the key is still held. A short press must not open it.
- **FR-2**: On now playing, MX1 must send play/pause on its release, and only if no long press came in between. Holding MX1 must send no play/pause.
- **FR-3**: A release of MX1 whose press now playing did not get (the key went down on another screen) must send no play/pause.
- **FR-4**: `AKA_KEY_SRC` and everything only it needs must be gone: its key map entry, pin setup, polling, debounce state and test fakes. The key name `src` is no longer accepted by `input inject` and `ui key`, and their help and error texts do not list it.
- **FR-5**: SW5 must not wake the player from light sleep and must not count as a held control in `aka_pm_controls_held()`. Knob, knob push and the MX keys wake it as before.
- **FR-6**: Texts on the display must name keys by function, never as `SRC` or `MX1` to `MX4`: `Pause`, `Prev`, `Next`, `Menu`. On the USB storage and USB audio screens, `Hold pause` replaces "SRC: go back" and "press SRC". Elsewhere for example `Menu: back`, `Menu: cancel`, `Menu: no`, `Prev -15s`, `Next +30s`. No text may be cut off, in both looks.
- **FR-7**: `docs/features.md` section 6, the controls line of `README.md` and comments in the code must describe the new keys. The flashing instructions with SW5 and SW6 stay.

## Non-functional requirements
- None

## Edge cases & error handling
- Button lock on: holding MX1 does nothing but show the lock notice, as every key.
- `sources` is already open: holding MX1 keeps it open once; one short press of MX4 leaves it.
- Holding MX1 on the hidden animation: the press goes to About as today, then `sources` opens. MX4 goes back to About.
- MX2, MX3, MX4 and the knob keep all their short, long and repeat functions.

## Out of scope
- Combinations of keys, and keys the user can assign
- Changing the 0.7 s (`AKA_INPUT_LONG_MS`)
- Changing the source picker itself or its menu entry "Sources"
- SW6: it is the chip reset, the firmware cannot see it

## Affected areas
- `firmware/aka_walkman/components/aka_core/include/aka_events.h`: `AKA_KEY_SRC` goes
- `firmware/aka_walkman/components/aka_input/`: key map, engine, pin setup, console, host tests and their fake
- `firmware/aka_walkman/components/aka_ui/aka_ui_console.c`: help text
- `firmware/aka_walkman/components/aka_pm/`: `aka_pm_sleep.c`, comment in `aka_pm_board.h`
- `firmware/aka_walkman/components/screens/aka_screen_extra/`: key handler in `aka_extra_state.c`, host tests
- `firmware/aka_walkman/components/screens/aka_screen_now_playing/`: MX1 handling in `aka_np_screen.c`, host tests
- `firmware/aka_walkman/components/screens/aka_screen_animation/`, `firmware/aka_walkman/components/screens/aka_screen_settings/`: comments and host tests that use `AKA_KEY_SRC`
- `firmware/aka_walkman/components/aka_usb_msc/aka_msc_screen.c`, `firmware/aka_walkman/components/aka_usb_audio/aka_uac_screen.c`: texts and comments
- `firmware/aka_walkman/components/aka_wifi/aka_wifi_ui.c`, `firmware/aka_walkman/components/screens/aka_screen_spoken/spoken_screens.c`, and any other screen that E-5 finds: key names in texts, and the host tests that compare them
- `firmware/aka_walkman/main/board_pins.h`: comment only
- `docs/features.md`, `README.md`

## Do not touch
- `PIN_BOOT_KEY` in `board_pins.h` and in `KEPT_PINS` of `aka_pm_sleep.c`: the pin stays defined and keeps its state in sleep
- `design/lcd/`: the reference design
- `firmware/recovery/`, `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`, KiCad files
- `specs/tickets/` of finished tickets: a record of what was built then
- Every other component than the ones under Affected areas

## Dependencies
- 055 and 056 (they redraw the same screens), 057 (it changes the same docs)
- 059 (the key layout: the same input code, and it settles which switch is play/pause)

## Decisions made
- **Agreed with the user**: SW5 is no longer used by the firmware; holding MX1 opens Sources; play/pause moves to the release; "Sources" stays in the menu; holding MX1 is also the way out of USB storage
- **Agreed with the user**: a long press and not a combination of keys, because the first key of a combination would already act
- **Agreed with the user**: the display names keys by function, because the ids MX1 to MX4 do not follow the places of the keys (059)
- **Decided by the ticket writer**: the enum entry is removed, not kept unused
- **Decided by the ticket writer**: runs after 055 to 057 and 059, to avoid merge conflicts
