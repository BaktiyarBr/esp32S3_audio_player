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
- **FR-2**: CPU frequency scaling with `esp_pm`: 80 MHz when idle, 160 MHz while playing 44.1/16 files, 240 MHz for hi-res, DSD and EQ; `aka_pm` sets the maximum frequency on `AKA_EVENT_PLAY_STARTED`/`_TRACK_CHANGED` from the format, and the lock held by the audio engine while playing (ticket 006) keeps the chip at that maximum.
- **FR-3**: When paused for more than 30 s the DAC is powered down (`aka_cs43131_power_down`) and the 1.8 V rail off; on resume it is re-initialised without audible artefacts and without changing the saved volume. After 60 s of pause with no input the chip enters light sleep. It wakes at once on the encoder, the encoder push (IO17) and the tactile button (IO0). The MX keys sit on resistor ladders whose voltage is no valid logic level, so a timer wakes the chip every 200 ms to sample them for at most 5 ms. USB insertion cannot wake it (VBUS is not sensed).
- **FR-4**: Auto-off setting `autooff` (menu: off, 5, 15, 30, 60 min; the console accepts 0-60): after that idle time `power_off` runs.
- **FR-5**: Low-battery policy: at `BATT_LOW` the volume limit is lowered to 80 % once with a toast; at `BATT_CRITICAL` playback pauses, state is saved and `power_off` runs after a 10 s warning screen unless the charge state becomes `charging`.
- **FR-6**: `CONFIG_AKA_PM_DRYRUN=y` (default n, tests only) makes auto-off use `aka_power_off(true)`. `pm status` prints the current state, CPU frequency, time to next transition and lock counts.

## Non-functional requirements
- **NFR-1**: From wake-up out of light sleep to audio playing takes at most 500 ms.

## Edge cases & error handling
- Key or encoder during a state transition: transition cancelled.
- Charging starts during the critical countdown: countdown cancelled.

## Out of scope
- Measuring current (user may do it with a meter)

## Affected areas
- `firmware/aka_walkman/components/aka_pm/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_pm`: owned by other tickets

## Dependencies
- 005 (DAC driver)
- 006 (audio engine and its hooks)
- 007 (power key and fuel gauge)
- 015 (player and session interface)
- 021 (input)
- 025 (settings registry)
- 026 (event, progress and error screens)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Timeouts as listed
