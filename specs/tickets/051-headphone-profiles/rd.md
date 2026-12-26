# 051: Headphone detect, automatic gain and per-headphone EQ profiles

**Status:** ready

## Summary
Detect headphones and their load, pick a matching gain, and apply an EQ profile for the specific headphone (AutoEq-style parametric presets), selectable by the user.

## Why
250 Ω headphones need a different gain than IEMs; EQ profiles per model are a popular hi-fi feature.

## User stories
- As a listener, I want the player to choose a safe gain for my headphones and apply the right EQ.

## Functional requirements
- **FR-1**: Load detection uses the CS43131 impedance measurement (`aka_cs43131_measure_load`, ticket 005). The board has no usable jack detection: HP_DETECT is tied to ground through R50 and the DAC interrupt pin is unconnected. The load is measured while audio is idle: at boot, before playback starts from stop, and with the menu item `Measure headphones` or `hp measure`. `hp status` prints `hp: present=<0|1> ohm=<n>`; present means 8 to 1000 Ω.
- **FR-2**: Auto gain: below 32 Ω `low`, 32 to 150 Ω `mid`, above 150 Ω `high` (the 250 Ω profile of ticket 005); `Auto` is a setting (default on) with manual `low|mid|high` override; when the measured load changes to another profile the volume is limited to the profile's safe start level (default -30 dB) and a toast shows the profile name.
- **FR-3**: Profiles file `/sdcard/.aka/profiles.json` (documented in `docs/profiles.md`): name, impedance range, gain, optional parametric EQ (10 bands: frequency, gain, Q, and a global preamp from the AutoEq format); `profile list|use <name>|off`; selected profile applies through `aka_dsp` and is remembered per name.
- **FR-4**: AutoEq `ParametricEQ.txt` files (`Filter N: ON PK Fc <Hz> Gain <dB> Q <q>` and `Preamp: <dB> dB`) copied to the card, by hand or through the file page of the web UI (ticket 037), are imported with `profile import <path>` or the menu item `Import profiles`, which imports every `.txt` in `/sdcard/.aka/profiles/`. The profile is named after the file.
- **FR-5**: If no load is found when playback is about to start, playback still starts, but at the safe start level (-30 dB), and the toast `No headphones?` appears. Unplugging during playback cannot be detected on this board; `docs/profiles.md` says so.

## Non-functional requirements
- None

## Edge cases & error handling
- Impedance reading out of range: keep the current gain, `hp: measure failed`.
- Profile with more than 10 filters: first 10 used with a warning.

## Out of scope
- Speaker output
- A bundled database of headphone models

## Affected areas
- `firmware/aka_walkman/components/aka_headphones/`: new component
- `docs/profiles.md`: file format

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_headphones`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 005 (DAC driver)
- 015 (player and session interface)
- 019 (DSP and volume)
- 022 (UI framework)
- 025 (settings registry)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: No plug or unplug detection, because the board does not support it
