# 051: Headphone detect, automatic gain and per-headphone EQ profiles

**Status:** ready

## Summary
Detect headphones and their load, pick a matching gain, and apply an EQ profile for the specific headphone (AutoEq-style parametric presets), selectable by the user.

## Why
250 Ω headphones need a different gain than IEMs; EQ profiles per model are a popular hi-fi feature.

## User stories
- As a listener, I want the player to choose a safe gain for my headphones and apply the right EQ.

## Functional requirements
- **FR-1**: `aka_headphones` polls `aka_cs43131_hp_present` (ticket 005) every 250 ms while the DAC is powered, and once after each DAC power-up. At the first poll that shows a plug, playing audio is paused with a fade-out. The load is measured only after the plug state has been `present` without a break for 1 s (a break restarts the 1 s), because the plug bounces while it slides in. After the measurement the gain and profile are applied and paused audio resumes. `hp status` prints `hp: present=<0|1> ohm=<n> gain=<low|mid|high>`, `hp measure` repeats the measurement. A plug-in logs `hp: plugged ohm=<n> gain=<g>`, a removal logs `hp: unplugged`.
- **FR-2**: Auto gain: below 32 Ω `low`, 32 to 150 Ω `mid`, above 150 Ω `high` (the 250 Ω profile of ticket 005); `Auto` is a setting (default on) with manual `low|mid|high` override; on every plug-in the matching gain is applied before any sound, the volume is lowered to the safe start level (default -30 dB) if it is higher, and a toast shows the value, for example `250 ohm HIGH`.
- **FR-3**: Profiles file `/sdcard/.aka/profiles.json` (documented in `docs/profiles.md`): name, impedance range, gain, optional parametric EQ (10 bands: frequency, gain, Q, and a global preamp from the AutoEq format); `profile list|use <name>|off`; the selected profile applies through `aka_dsp` and is remembered. With `Auto` on, plugging in selects the first profile whose impedance range contains the measured value; a profile the user picks by hand for that range is preferred next time.
- **FR-4**: AutoEq `ParametricEQ.txt` files (`Filter N: ON PK Fc <Hz> Gain <dB> Q <q>` and `Preamp: <dB> dB`) copied to the card, by hand or through the file page of the web UI (ticket 037), are imported with `profile import <path>` or the menu item `Import profiles`, which imports every `.txt` in `/sdcard/.aka/profiles/`. The profile is named after the file.
- **FR-5**: Unplugging pauses playback within 1 s and sets gain `low`. Playback does not resume by itself on the next plug-in after an unplug. With nothing plugged in, `play` still works and the toast `No headphones` appears.
- **FR-6**: Each measurement, on plug-in and by `hp measure`, calls `aka_cs43131_measure_load` twice. It is valid only when both calls succeed and the two values differ by no more than 15 % of the lower value or 2 Ω, whichever is larger; the lower value is used. Anything else is a failed measurement, with no automatic retry.

## Non-functional requirements
- None

## Edge cases & error handling
- Measurement fails, is out of range, or the two values disagree: gain `low` (the safe choice), volume at the safe start level, `hp: measure failed`.
- Profile with more than 10 filters: first 10 used with a warning.
- Plug pulled during the 1 s wait or the measurement: measurement is dropped, state is unplugged, no gain change to a higher level.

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
- **Agreed with the user**: HP_DETECT is now connected on the board with inverted polarity; use it to detect headphones, measure their impedance and choose the settings from it; wait for a stable plug, reject readings outside 8-1200 Ω, measure twice and use low gain unless both agree (the first reading on the real board was wrong while the plug was still sliding in); Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: A failed measurement falls back to low gain; the agreement limit is 15 % or 2 Ω; waiting and measuring interrupt playback for about 4 s
