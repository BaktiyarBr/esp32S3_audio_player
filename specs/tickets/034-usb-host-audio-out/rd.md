# 034: USB host: play to USB earphones or a USB DAC

**Status:** draft

## Summary
With a USB-C cable and a USB audio device attached, the player acts as USB host and sends audio to it instead of the 3.5 mm jack.

## Why
Requested: wired USB earphones must work.
**Parked (stays draft):** the board cannot do this today. J2 has fixed device-role CC pull-downs and no 5 V output. The ticket needs a board rework (VBUS source, CC pull-ups or a role controller) before it can be marked ready.

## User stories
- As a listener, I want to plug USB-C earphones into the player and hear music.

## Functional requirements
- **FR-1**: Mode `usb_host` runs the ESP-IDF USB host library with the Espressif `usb_host_uac` driver (UAC1, full speed); it provides 5 V on the connector through the board's OTG power path when the feasibility report (031) says that exists, else log `usb: host needs vbus power` and stop.
- **FR-2**: The attached device's endpoints are parsed; the best supported format (16/24-bit, up to the device's full-speed maximum) is chosen, logged as `usb: host device=<vid:pid> rate=<n> bits=<n>`; the player's engine output is routed to USB instead of the CS43131 (the DAC is powered down) and routed back on unplug.
- **FR-3**: Volume uses the device's feature unit if it has one, otherwise software gain.
- **FR-4**: The device's own buttons (play/pause, volume) are mapped through HID events when present.

## Non-functional requirements
- **NFR-1**: Underruns at most 1 per 10 minutes.

## Edge cases & error handling
- Device not audio class: `usb: unsupported device`.
- Device removed during playback: pause and route back to the jack, no crash.

## Out of scope
- Bluetooth earphones (parked)
- Capture

## Affected areas
- `firmware/aka_walkman/components/aka_usb_host/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_usb_host`: owned by other tickets

## Dependencies
- 006 (audio engine and its hooks)
- 031 (USB verdict)
- 035 (mode manager)
- Board rework: VBUS source and CC role control on J2

## Decisions made
- **Agreed with the user**: Parked until a board rework; Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Output route switch is done through `aka_audio_set_sink` (ticket 006)
