# 031: USB OTG wiring feasibility report

**Status:** ready

## Summary
Read the schematic and netlist and write `docs/usb-feasibility.md`: do the ESP32-S3's native USB pins (IO19/IO20) reach the USB-C connector, how are they shared with the CP2102N, what is needed for device audio, mass storage and host modes, and what changes if not.

## Why
Tickets 032 and 033 depend on the answer; the README says USB audio is optional and the pins may only go to the CP2102N.
Known from the netlist when this ticket was written, to be confirmed by the report: IO19/IO20 go through U7 (USBLC6) to J2, the battery-side USB-C port, while the CP2102N has its own port J5; J2 has fixed 5.1 kΩ pull-downs on CC1/CC2 (device role only), no 5 V source, and VBUS is not connected to any GPIO.
Confirmed on the real board on 2026-12-26: with J2 connected, a computer sees the S3 itself as USB device 303a:1001 (`/dev/ttyACM0`), with the same MAC address as over the CP2102N on J5, so the device data path works.

## User stories
- As the project owner, I want to know whether USB audio and mass storage are possible on this board.

## Functional requirements
- **FR-1**: `docs/usb-feasibility.md` states, with net names and reference designators from `aka_walkman.net`/`*.kicad_sch`, where USB D+/D- go (connector, CP2102N, S3 IO19/IO20), whether VBUS sensing exists, and how the S3 would be placed in download mode.
- **FR-2**: It gives a verdict for each mode (USB device audio, mass storage, host with a USB-C earphone) as `possible`, `possible with a rework` (listing the exact change: parts, pads or wires) or `not possible`, plus the full-speed (12 Mbit/s) bandwidth limit for each.
- **FR-3**: It lists the source of every claim (file and line or net) and what could not be verified.
- **FR-4**: It does not modify any KiCad file.

## Non-functional requirements
- None

## Edge cases & error handling
- Netlist ambiguous: say so and list what a multimeter check on the board would settle.

## Out of scope
- Changing the board
- Writing any firmware

## Affected areas
- `docs/usb-feasibility.md`: report

## Do not touch
- `*.kicad_*`, `firmware/`: read only

## Dependencies
- 001 (skeleton: the build and host-test checks need `firmware/aka_walkman/`)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: This is a document ticket: its checks are about the document's content
