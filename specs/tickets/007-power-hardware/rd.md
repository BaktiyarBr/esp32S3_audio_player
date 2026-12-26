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
- **FR-1**: `aka_power` alone owns `PIN_PWR_INT` (IO17). The LTC2954 pulls it low while the encoder knob is pressed; this is both the power button and the encoder push. The component posts `AKA_EVENT_PWR_KEY_DOWN` and `AKA_EVENT_PWR_KEY_UP` (with the hold time in ms). When the knob has been held for 3 s it logs `power: hold 3000 ms, powering off` and runs `aka_power_off(false)`. The press that switched the player on is ignored until its release.
- **FR-2**: `aka_power_off(bool dry_run)` calls `aka_shutdown_run(2000)` (ticket 001) and then drives KILL low (hard cut). With `dry_run` the handlers run too, but KILL is not touched and it logs `power: shutdown sequence done (dry)`.
- **FR-3**: Fuel gauge MAX17048 (I2C 0x36): `aka_power_status()` returns state of charge in percent, battery millivolts, charge rate in %/h and charge state. Values are read every 5 s; `batt` prints `power: soc=<n> mv=<n> rate=<n> state=<charging|discharging|full|unknown>`.
- **FR-4**: Charge state is inferred from the fuel gauge, because the BQ25185 has no I2C, its STAT1/STAT2 pins are unconnected and VBUS is not sensed on this board: `charging` when the charge rate is at least +1 %/h for two reads in a row, `full` when soc is at least 98 and the rate is between -1 and +1 %/h, `unknown` when the gauge does not answer, else `discharging`. A change posts `AKA_EVENT_CHARGE_CHANGED`.
- **FR-5**: Battery events: `AKA_EVENT_BATT_LOW` at 10 %, `AKA_EVENT_BATT_CRITICAL` at 3 % (each once per crossing, with 2 % hysteresis).
- **FR-6**: Console: `batt`, `power off dry`, `power off` (real cut).

## Non-functional requirements
- **NFR-1**: Reading status takes under 10 ms and never holds the I2C bus for more than 5 ms.

## Edge cases & error handling
- Fuel gauge not responding: log `power: fuel gauge missing`, report soc=-1, no battery events.
- `power off` with USB power present behaves the same; the log line before the cut is `power: KILL asserted`.
- The LTC2954 cuts power by itself after about 6.5 s of holding the knob (C4 = 1 µF); this hardware fallback is documented in the component header.
- Real `power off` on the bench cuts power: only the user runs it (human check).

## Out of scope
- Sleep/power saving policy (ticket 027)
- UI of battery icon (ticket 022)

## Affected areas
- `firmware/aka_walkman/components/aka_power/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_power`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 004 (console)

## Decisions made
- **Agreed with the user**: Holding the encoder knob for 3 s powers the player off; Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Hold 3 s to power off; Hysteresis 2 %; charge state may lag by about a minute because the gauge averages its rate
