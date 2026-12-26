# 026: Extra screens: splash, VU meter, source picker, warnings

**Status:** ready

## Summary
Boot splash, spectrum/VU meter, source picker, low-battery and charging screens, update progress, error screens and the lock indicator.

## Why
Completes the UI described in `docs/features.md` section 12.

## User stories
- As a listener, I want clear screens for sources, battery, errors and locked state.

## Functional requirements
- **FR-1**: Boot splash: logo bitmap and `fw <version>` for at least 1 s, shown by `aka_screens` at boot without delaying `boot ok` by more than 1 s.
- **FR-2**: Spectrum/VU: 12-band bars with peak hold (fall 1 px per 60 ms) fed from a tap on the output (FFT size 1024 on core 0 at low priority), 15 frames per second; a second mode shows two VU bars.
- **FR-3**: Source picker lists the sources enabled by build flags (Local SD, AirPlay, USB, Network clients) with icons, disabled ones greyed; select emits `AKA_EVENT_SOURCE_SELECT` (mode switching is ticket 035).
- **FR-4**: Low-battery toast at `AKA_EVENT_BATT_LOW`, full-screen warning at critical, charging animation (battery icon fills) while charging and the player is idle.
- **FR-5**: Progress screen for firmware update (`ui progress <0-100> <text>`), error screens with codes (`E01 NO SD`, `E02 DAC FAULT`, `E03 UPDATE FAILED`) triggered by events or `ui error <code>`.
- **FR-6**: Lock overlay: a lock icon in the status bar while locked and a 1 s `LOCKED` toast on key presses.

## Non-functional requirements
- **NFR-1**: Spectrum drawing never raises underruns.

## Edge cases & error handling
- No signal: bars at zero.
- Unknown error code: shows `E?? <code>`.

## Out of scope
- Mode switching logic (035)

## Affected areas
- `firmware/aka_walkman/components/aka_screens/extra/`: new screen module

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- components/aka_* other than aka_screens: owned by other tickets

## Dependencies
- 022, 007

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Logo is a 64×32 1-bit bitmap drawn from text `aka` in the large font if no logo asset exists
