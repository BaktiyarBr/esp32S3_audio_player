# 035: Runtime mode manager

**Status:** ready

## Summary
Component `aka_mode` runs one heavy stack at a time (Local, AirPlay/network sink, network client, USB DAC, USB storage, USB host, Setup/update), stopping the old one and freeing its memory before starting the next, per `docs/features.md` section 16.

## Why
RAM and the single USB OTG port cannot serve every feature at once.

## User stories
- As a listener, I want to pick a source and have the player switch cleanly.
- As a developer, I want a place to hook a new stack in.

## Functional requirements
- **FR-1**: `AKA_MODE_STACK(name, start_fn, stop_fn, needs)` registers a stack; `needs` lists resources (`wifi`, `usb_otg`, `ble_ok`, `psram_mb`).
- **FR-2**: `mode list`, `mode set <name>` and `mode get` console commands; `mode set` stops the active stack, waits for `stop_fn` (timeout 5 s, else logs and forces), checks the new stack's needs (no two USB roles, enough free PSRAM), starts it and logs `mode: <old> -> <new> ok free_int=<n> free_psram=<n> ms=<n>`.
- **FR-3**: Modes: `local` (default, Wi-Fi off), `airplay` (AirPlay + DLNA together), `netclient:<name>` (one of the network clients), `usb_dac`, `usb_storage`, `usb_host`, `setup` (AP portal and web UI). A stack that is not built in is not listed.
- **FR-4**: Switching must not leak: after going `local -> X -> local` ten times the internal heap is within 8 KB and PSRAM within 64 KB of the starting values.
- **FR-5**: A mode switch takes at most 3 s for stacks without Wi-Fi association and the player is paused with a fade-out before the switch.
- **FR-6**: Setting `boot_mode` is `local` (default), `last` or a mode name; the last mode is stored on every switch. `AKA_EVENT_SOURCE_SELECT` from the source picker calls `mode set`.

## Non-functional requirements
- **NFR-1**: Mode switches never cause a panic or watchdog reset.

## Edge cases & error handling
- Stop timeout: forced stop, `mode: warn stop timeout name=<n>`.
- Requested mode needs more PSRAM than free: `ERR no memory`, old mode stays.
- Two USB roles: `ERR usb busy`.

## Out of scope
- The stacks themselves (032-045)

## Affected areas
- `firmware/aka_walkman/components/aka_mode/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_mode`: owned by other tickets

## Dependencies
- 015 (player and session interface)
- 025 (settings registry)
- 026 (event, progress and error screens)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Stop timeout 5 s
