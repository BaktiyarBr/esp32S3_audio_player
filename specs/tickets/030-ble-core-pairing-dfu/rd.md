# 030: BLE core, pairing manager and BLE DFU

**Status:** ready

## Summary
NimBLE stack on demand, device name, bonding with a passkey shown on the LCD, a paired-devices list, auto-reconnect advertising, and a BLE firmware update service.

## Why
BLE is the only Bluetooth radio on the S3; remote control, ANCS and phone-based updates all need it.

## User stories
- As the owner, I want to pair my phone and update firmware from it.

## Functional requirements
- **FR-1**: `ble on|off` starts and stops the stack (memory freed on `off`, checked by free heap); it advertises as `aka_walkman` and logs `ble: advertising name=aka_walkman`.
- **FR-2**: Pairing uses LE Secure Connections with display-only I/O capability: a 6-digit passkey is shown on the LCD (`PAIR 123456`); bonds persist in NVS; at most 8 bonds, oldest replaced; `ble list` prints `ble: bond <n> <address>`, `ble forget <n|all>`.
- **FR-3**: Auto-reconnect: when on and bonded devices exist, directed advertising to the last device for 10 s, then undirected.
- **FR-4**: BLE DFU service (custom 128-bit UUID documented in `docs/ble.md`): control point (start with image size, version, SHA-256; abort; finish) and data characteristic with 240-byte chunks carrying an offset and CRC-16; the firmware requests a resend of a bad chunk and can resume at the last good offset within 60 s of a disconnect; the finished image goes through the ticket 029 verification and install.
- **FR-5**: Settings menu gets (through ticket 025 registration) `Bluetooth` on/off and a `Paired` screen (list, forget).
- **FR-6**: `tools/ble_dfu.py <address> <bin> <sig>` (Python with `bleak`) pushes an image from a computer with Bluetooth.

## Non-functional requirements
- **NFR-1**: Stack on adds at most 90 KB of internal RAM and `ble off` returns it (within 5 KB).

## Edge cases & error handling
- Pairing rejected or timed out after 30 s: back to idle with `ble: pairing failed`.
- DFU interrupted and not resumed within 60 s, or aborted: partial image discarded, running slot untouched.
- Ninth bond: oldest removed.

## Out of scope
- A2DP and other Classic Bluetooth profiles (parked: needs an added module)
- AMS/ANCS (046)

## Affected areas
- `firmware/aka_walkman/components/aka_ble/`: new component
- `firmware/aka_walkman/components/screens/aka_screen_bluetooth/`: Bluetooth and paired-devices screens
- `docs/ble.md`: protocol description
- `firmware/aka_walkman/tools/ble_dfu.py`: DFU client

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_ble`, `aka_screen_bluetooth`: owned by other tickets

## Dependencies
- 022 (UI framework)
- 025 (settings registry)
- 029 (OTA)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Bluetooth audio (A2DP source/sink, earphones, car) is parked until a Classic module is chosen; Chunk size 240 bytes
