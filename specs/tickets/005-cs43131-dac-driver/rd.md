# 005: CS43131 DAC driver

**Status:** ready

## Summary
Component `aka_cs43131` powers, resets and configures the CS43131 headphone DAC over the shared I2C bus: rails, clocking for the 24.576 MHz crystal and the 44.1 kHz family, volume, mute, gain/class-H and power-down.

## Why
No sound without a working DAC driver. The old Arduino sketch has a working driver for 250 ohm headphones that must be ported.

## User stories
- As a listener, I want clean sound from the 3.5 mm jack, so that music plays at the right volume and quality.

## Functional requirements
- **FR-1**: `aka_cs43131_init()` performs the power-up sequence from `firmware/player_250ohm/cs43131.h` and the datasheet in `datasheets/`: enable the 1.8 V rail (RAIL_1V8), release reset (DAC_RST), read the device ID over I2C and log `cs43131: id=0x<id> rev=<rev>`.
- **FR-2**: `aka_cs43131_set_format(rate, bits)` configures clocking: 48 kHz family from the 24.576 MHz crystal, 44.1 kHz family through the DAC PLL (as in the sketch's tests); it supports 44100, 48000, 88200, 96000, 176400 and 192000 Hz at 16, 24 and 32 bits, and 352800 Hz at 24 bits only (used by DoP), and logs `cs43131: format rate=<n> bits=<n> clk=<xtal|pll>`.
- **FR-3**: `aka_cs43131_set_volume_db(db)` accepts -80..0 dB in 0.5 dB steps (clamped, with a warning when clamped) and `aka_cs43131_mute(bool)`; `aka_cs43131_set_gain(profile)` selects the output level: `low` = OUT_FS 00 (0.5 Vrms full scale), `mid` = OUT_FS 01 (1 Vrms), `high` = OUT_FS 10 (1.41 Vrms, the 250 ohm setting of the sketch). HV mode (1.73/2 Vrms) is never enabled.
- **FR-4**: `aka_cs43131_power_down()` mutes, stops clocks, asserts reset and turns the 1.8 V rail off; `init` can be called again afterwards.
- **FR-5**: Console commands: `dac id`, `dac vol <db>`, `dac mute <0|1>`, `dac gain <low|mid|high>`, `dac regs` (dumps 16 key registers as `reg 0x<addr>=0x<val>`), `dac fmt <rate> <bits>`, `dac off`, `dac on`.
- **FR-6**: `aka_cs43131_set_dop(bool)` switches the serial port between PCM and DSD-over-PCM decoding while muted.
- **FR-7**: The driver registers a shutdown handler (`AKA_SHUTDOWN`, priority 300) that calls `aka_cs43131_power_down()`.
- **FR-8**: Headphone detect: the HP_DETECT pin is wired to the jack with inverted polarity (high = plugged; the DAC expects low = plugged), so the driver writes `0xEA` to register 0xD0000 (detect enabled, `HPDETECT_INV`=1, 250 ms debounce both ways) after every init. `aka_cs43131_hp_present(bool *)` reads the debounced plug state from register 0xD0001: plugged only when bit 6 is set and bit 5 is clear (`0x40`); `0x20` and the in-between value `0x00` both count as not plugged. The DAC interrupt pin is unconnected, so callers poll. `CONFIG_AKA_HP_DETECT_INV` (default y) allows the other polarity. Console: `dac hp` prints `cs43131: hp present=<0|1> reg=0x<val>`.
- **FR-9**: `aka_cs43131_measure_load(float *ohm)` runs the DC load measurement of datasheet section 5.14.1 on both channels with the headphone amplifier off, checks the unplugged, out-of-range and amplifier-on error flags in register 0xF0003, always switches the measurement block off again, and returns the lower of the two values. It returns `ESP_ERR_INVALID_STATE` while audio is playing, `ESP_ERR_NOT_FOUND` when nothing is plugged in and `ESP_ERR_INVALID_RESPONSE` when a channel is outside the 8-1200 Ω range. The driver must check the range on the ohm values themselves, not only the out-of-range flag: on the real board a half-inserted plug gave 0.5 and 5.0 Ω with no error flag set. Console: `dac load` prints `cs43131: load ohm_a=<n> ohm_b=<n>`.

## Non-functional requirements
- **NFR-1**: Init takes under 500 ms; no audible pop on the headphone jack (human check).

## Edge cases & error handling
- No ACK from the DAC: log `cs43131: init failed (no ack)`, return an error, the system keeps booting.
- Volume outside range is clamped, not rejected.
- Wrong rate: return `ESP_ERR_INVALID_ARG`, keep the old format.

## Out of scope
- Streaming audio data (ticket 006)
- DSD mode (ticket 014)
- Using the load measurement for automatic gain (ticket 051)

## Affected areas
- `firmware/aka_walkman/components/aka_cs43131/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_cs43131`: owned by other tickets

## Dependencies
- 001 (skeleton, pins, core services)
- 004 (console)

## Decisions made
- **Agreed with the user**: HP_DETECT is now connected on the board with inverted polarity (confirmed on the board on 2026-12-26: `0xEA` gives `0x20` with the jack empty and `0x40` with a plug in; seated headphones measured 22.5 and 22.2 Ω); values outside 8-1200 Ω are rejected; Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: A 250 ms debounce and polling, because the DAC interrupt pin is not wired; Default volume at init is -30 dB (matches the sketch); Register-level detail follows the datasheet and the sketch; the worker must not copy sketch code that is Arduino-specific
