# 027: Power saving and low-battery policy

**Status:** ready

## Summary
Component `aka_pm` lowers power use: backlight and display timeout, CPU frequency scaling, light sleep when idle, DAC and rail power-down when idle, optional auto-off, and the low-battery behaviour.

## Why
A portable player must last for hours.

## User stories
- As a listener, I want a long battery life without thinking about it.

## Functional requirements
- **FR-1**: States logged as `pm: state=<active|dim|display_off|idle_sleep> cpu_mhz=<n>`: after the backlight timeout (setting, default 10 s) the backlight dims then turns off; the display is powered down after 60 s idle.
- **FR-2**: CPU frequency scaling with `esp_pm`: 80 MHz when idle, 160 MHz while playing 44.1/16 files, 240 MHz for hi-res, DSD and EQ; locks are taken by the audio engine and decoders so playback never underruns because of scaling.
- **FR-3**: When paused for more than 30 s the DAC is powered down (`aka_cs43131_power_down`) and the 1.8 V rail off; on resume it is re-initialised without audible artefacts and without changing the saved volume. After 60 s of pause with no input the chip enters light sleep, waking on key, encoder, power-key interrupt or USB insertion.
- **FR-4**: Auto-off setting (off, 5, 15, 30, 60 min): after that idle time `power_off` runs.
- **FR-5**: Low-battery policy: at `BATT_LOW` the volume limit is lowered to 80 % once with a toast; at `BATT_CRITICAL` playback pauses, state is saved and `power_off` runs after a 10 s warning screen unless charging starts.
- **FR-6**: `pm status` prints the current state, CPU frequency, time to next transition and lock counts.

## Non-functional requirements
- **NFR-1**: Waking from light sleep to audio playing takes at most 500 ms.

## Edge cases & error handling
- Wake by USB insertion or key during state transition: transition cancelled.
- Charging starts during the critical countdown: countdown cancelled.

## Out of scope
- Measuring current (user may do it with a meter)

## Affected areas
- `firmware/aka_walkman/components/aka_pm/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_pm: owned by other tickets

## Dependencies
- 005, 007, 015, 021

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Timeouts as listed
