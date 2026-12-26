# 046: iPhone media remote and notifications over BLE (AMS and ANCS)

**Status:** ready

## Summary
Use the BLE link to a bonded iPhone: Apple Media Service (now-playing info and remote control of whatever the iPhone plays) and Apple Notification Center Service (incoming call and message alerts on the LCD).

## Why
iPhone integration without audio: control the phone from the player's keys.

## User stories
- As an iPhone user, I want the player's keys to control my phone's music and to see who calls.

## Functional requirements
- **FR-1**: After pairing (ticket 030) the player discovers the iPhone's AMS GATT service, subscribes to Player (state, volume), Queue and Track entities (title, artist, album, duration) and publishes them as the session `PHONE` (ticket 015), so the now-playing screen shows them. The main menu item `Phone` activates this session.
- **FR-2**: Remote commands: play/pause, next, previous, volume up/down, like/dislike if offered, mapped to the session commands while the `PHONE` session is active.
- **FR-3**: ANCS: incoming notifications are received; calls and messages show a toast with the app name and title for 5 s (`ancs: call from <name>`); notification categories can be switched on/off in the settings menu.
- **FR-4**: Reconnection and re-subscription happen automatically; AMS/ANCS can be switched with `ble ams on|off` and the memory returned.

## Non-functional requirements
- None

## Edge cases & error handling
- iPhone not providing AMS (nothing playing): screen shows `Phone idle`.
- Long notification text truncated and marqueed.

## Out of scope
- Audio from the iPhone (see AirPlay/USB tickets)

## Affected areas
- `firmware/aka_walkman/components/aka_ams_ancs/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_ams_ancs`: owned by other tickets

## Dependencies
- 015 (player and session interface)
- 022 (UI framework)
- 023 (now-playing screen)
- 025 (settings registry)
- 030 (BLE core)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: No audio, control and metadata only
