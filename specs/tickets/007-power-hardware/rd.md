# 007: Power hardware: KILL line, charger and fuel gauge

**Status:** ready

## Summary
Component `aka_power` handles the LTC2954 power controller (power key interrupt and the KILL line), reads the MAX17048 fuel gauge and BQ25185 charger status over I2C, and runs a safe shutdown sequence.

## Why
A portable player needs correct on/off behaviour and battery state. KILL cuts the board's power, so it must be handled exactly.

## User stories
- As a listener, I want the power key to turn the player off safely, so that nothing on the SD card gets corrupted.
- As the UI, I want battery percentage and charging state.

## Functional requirements
- **FR-1**: Power key events from the LTC2954 INT pin are posted as `AKA_EVENT_PWR_SHORT` and `AKA_EVENT_PWR_LONG` (long press threshold 1.5 s).
- **FR-2**: `aka_power_off(bool dry_run)` runs: post `AKA_EVENT_SHUTDOWN` (listeners stop audio and unmount), wait up to 2 s for listeners to acknowledge, mute and power down the DAC, then drive KILL low (hard cut). With `dry_run` it logs `power: shutdown sequence done (dry)` and does not touch KILL.
- **FR-3**: Fuel gauge MAX17048 (I2C 0x36): `aka_power_status()` returns state of charge in percent, battery millivolts, `charging`, `vbus_present`. Values are read every 5 s and logged by the console command `batt` as `power: soc=<n> mv=<n> charging=<0|1> vbus=<0|1>`.
- **FR-4**: Charger BQ25185 status is read as the datasheet in `datasheets/` allows (I2C if present, otherwise its status pins from `board_pins.h`); charge state is one of `none`, `charging`, `done`, `fault`.
- **FR-5**: Battery events: `AKA_EVENT_BATT_LOW` at 10 %, `AKA_EVENT_BATT_CRITICAL` at 3 % (each once per crossing, with 2 % hysteresis).
- **FR-6**: Console: `batt`, `power off dry`, `power off` (real cut).

## Non-functional requirements
- **NFR-1**: Reading status takes under 10 ms and never holds the I2C bus for more than 5 ms.

## Edge cases & error handling
- Fuel gauge not responding: log `power: fuel gauge missing`, report soc=-1, no battery events.
- `power off` with USB power present: the board stays on only if the hardware keeps the rail (J5 jumper); document this in the log message `power: KILL asserted`.
- Real `power off` on the bench cuts power: only the user runs it (human check).

## Out of scope
- Sleep/power saving policy (ticket 027)
- UI of battery icon (ticket 022)

## Affected areas
- `firmware/aka_walkman/components/aka_power/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_power: owned by other tickets

## Dependencies
- 001, 004

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Long press = 1.5 s; Hysteresis 2 %
