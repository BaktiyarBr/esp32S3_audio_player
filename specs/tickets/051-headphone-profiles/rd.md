# 051: Headphone detect, automatic gain and per-headphone EQ profiles

**Status:** ready

## Summary
Detect headphones and their load, pick a matching gain, and apply an EQ profile for the specific headphone (AutoEq-style parametric presets), selectable by the user.

## Why
250 Ω headphones need a different gain than IEMs; EQ profiles per model are a popular hi-fi feature.

## User stories
- As a listener, I want the player to choose a safe gain for my headphones and apply the right EQ.

## Functional requirements
- **FR-1**: Headphone presence and impedance are read from the CS43131's detection features (headphone-load/impedance measurement and jack detect in its datasheet) or, if the jack has a detect switch wired in the netlist, from that GPIO; `hp status` prints `hp: present=<0|1> ohm=<n>`.
- **FR-2**: Auto gain: below 32 Ω `low`, 32 to 150 Ω `mid`, above 150 Ω `high` (the 250 Ω profile of ticket 005); `Auto` is a setting (default on) with manual `low|mid|high` override; at insertion the volume is limited to the profile's safe start level (default -30 dB) and a toast shows the profile name.
- **FR-3**: Profiles file `/sdcard/.aka/profiles.json` (documented in `docs/profiles.md`): name, impedance range, gain, optional parametric EQ (10 bands: frequency, gain, Q, and a global preamp from the AutoEq format); `profile list|use <name>|off`; selected profile applies through `aka_dsp` and is remembered per name.
- **FR-4**: A profile import works from the web UI (ticket 037) and from a file copied to the card; AutoEq `ParametricEQ.txt` (`Filter N: ON PK Fc <Hz> Gain <dB> Q <q>`) is accepted by `profile import <path>`.
- **FR-5**: Unplugging pauses playback and restores the speaker-safe start volume.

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
- components/aka_* other than aka_headphones: owned by other tickets

## Dependencies
- 005, 019, 021 (optional)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: If the netlist has no jack-detect pin, detection relies on the DAC; the choice and evidence are written in `docs/profiles.md`
