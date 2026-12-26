# 019: DSP: volume curve, ReplayGain and parametric EQ

**Status:** ready

## Summary
Component `aka_dsp` sits between the player and the output engine: a perceptual volume curve mapped to the DAC's volume, ReplayGain (track/album/off), and a 10-band parametric/preset equaliser.

## Why
Volume steps must feel even, loudness must match between albums, and users want tone control.

## User stories
- As a listener, I want even volume steps, equal loudness across albums and an equaliser.

## Functional requirements
- **FR-1**: `vol <0-100>` maps to -80..0 dB with a logarithmic curve (step 1 near 0 dB changes at most 1 dB, near the bottom at most 3 dB), set through the DAC; `vol` prints `dsp: vol=<n> db=<x>`; the default is 30 (about -30 dB, from the old sketch).
- **FR-2**: ReplayGain: `rg off|track|album` uses the tags from ticket 017 (falls back to track gain when album gain is missing, `0 dB` when none), adds a preamp (`rg preamp <db>`, -12..+12) and applies gain in software; if the gain would clip (peak × gain above full scale), a soft limiter or reduced gain is used and `dsp: rg limited` is logged.
- **FR-3**: EQ: 10 peaking filters at 32, 64, 125, 250, 500, 1k, 2k, 4k, 8k, 16k Hz, gain -12..+12 dB, Q 0.3..4 (default 1.0), implemented as biquads in 32-bit float with 32-bit integer output and TPDF dither only when the output bit depth is below the internal depth. Presets: Flat, Warm, Bass+, Vocal, Custom; `eq preset <name>`, `eq band <i> <hz> <gain_db> <q>`, `eq on|off`.
- **FR-4**: EQ off or preset Flat is bit-exact bypass (output equals input), checked by CRC.
- **FR-5**: Filter coefficients recalculated for the track's sample rate on rate change; processing runs through the hook `aka_audio_set_process` (ticket 006) on core 1 with at most 5 ms added latency.
- **FR-6**: CPU use of EQ at 192 kHz/24-bit stereo with all ten bands active is at most 40 % of core 1, reported as `dsp: cpu_pct=<n>` by `dsp stats`.

## Non-functional requirements
- **NFR-1**: Processing never allocates in the audio path.
- **NFR-2**: Parameter changes apply without clicks (coefficients ramp over 10 ms).

## Edge cases & error handling
- Gain tag missing or malformed: 0 dB, no error.
- Sample rate not supported by the filter tables: EQ bypassed with `dsp: eq bypass rate=<n>`.

## Out of scope
- EQ screen beyond the preset item in the settings menu (025) and the web UI (037)
- Per-headphone profiles (051)

## Affected areas
- `firmware/aka_walkman/components/aka_dsp/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_dsp`: owned by other tickets

## Dependencies
- 002 (fixture pack)
- 005 (DAC driver)
- 006 (audio engine and its hooks)
- 015 (player and session interface)
- 017 (tags and cover)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: EQ bands as listed; Volume default 30
