# 039: Multi-room playback (AirPlay 2 groups with PTP timing)

**Status:** ready

## Summary
Enable the upstream multi-room support so the player can play in sync with other AirPlay 2 speakers in a group started from the iPhone.

## Why
Part of the target feature set from the reference project.

## User stories
- As a listener, I want the player to play in sync with other speakers.

## Functional requirements
- **FR-1**: The player joins an AirPlay 2 multi-room group from the iPhone's Control Center and plays the shared stream; PTP timing from the group leader is used to schedule samples.
- **FR-2**: `airplay: ptp offset_us=<n>` is logged every 10 s; at steady state |offset| is at most 2000 µs against the leader for a 10 minute run.
- **FR-3**: The audio output start is aligned using the stream's presentation time; drift is corrected by resampling slightly (at most ±200 ppm) without audible artefacts.
- **FR-4**: Leaving the group and rejoining works without a reboot; the display shows `Group` in the status bar while in a group.
- **FR-5**: Setting `multiroom=off` disables group participation and frees its memory.

## Non-functional requirements
- **NFR-1**: Additional memory over single-speaker AirPlay is at most 512 KB PSRAM.

## Edge cases & error handling
- Leader disappears: continue alone for 5 s then stop with `airplay: group lost`.
- PTP not reachable: fall back to single-speaker playback with a log line.

## Out of scope
- Single-speaker AirPlay (038)

## Affected areas
- `firmware/aka_walkman/components/aka_airplay/`: enable and configure the upstream multi-room code

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_airplay`: owned by other tickets

## Dependencies
- 038 (AirPlay)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Only configuration and glue code; protocol work stays upstream
