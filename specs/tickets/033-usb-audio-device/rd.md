# 033: USB audio device (DAC mode) for iPhone 15+ and computers

**Status:** ready

## Summary
The player appears as a USB Audio Class 2 sound card; audio sent by a computer or an iPhone 15 or later (USB-C) is played through the CS43131. This also serves as the line-in/DAC passthrough mode.

## Why
A planned iPhone route and the desktop DAC mode.

## User stories
- As a listener, I want to plug my phone or computer into the player and use it as a DAC.

## Functional requirements
- **FR-1**: Mode `usb_dac` starts TinyUSB UAC2 on the S3 USB pins: stereo playback endpoint with rates 44.1, 48, 88.2 and 96 kHz at 16 and 24 bit, and 176.4 and 192 kHz at 16 bit only (24 bit at those rates exceeds the 1023 bytes per ms of a USB full-speed isochronous endpoint), feedback endpoint for rate matching, volume and mute controls mapped to the DAC; the device shows as `aka_walkman`.
- **FR-2**: Received audio is fed to `aka_audio`; when the host changes rate or bit depth the engine reconfigures click-free; log `usb: uac rate=<n> bits=<n>`.
- **FR-3**: Host volume and mute change the DAC volume; the player's own volume keys are inactive in this mode and the display shows the source `USB DAC`, rate and bit depth.
- **FR-4**: `usb stats` prints the counters. Buffering absorbs clock drift: over a 10 minute stream underruns plus overflows are at most 2, and `usb: uac stats` prints `underruns=<n> overflows=<n> buffered_ms=<n>`.
- **FR-5**: Hot-plug: unplugging stops audio with a fade-out; replugging resumes.

## Non-functional requirements
- **NFR-1**: Added latency (host to DAC) at most 60 ms.

## Edge cases & error handling
- Host sends 32-bit or an unsupported rate: not offered in the descriptors.
- No host (cable unplugged or a plain charger, no USB start-of-frame for 5 s): mode idles, `usb: no host`. VBUS cannot be sensed on this board, so the device descriptor says self-powered.

## Out of scope
- Host mode (playing to USB earphones or a USB DAC)
- Microphone / capture

## Affected areas
- `firmware/aka_walkman/components/aka_usb_audio/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Every other component under `firmware/aka_walkman/components/` than `aka_usb_audio`: owned by other tickets

## Dependencies
- 006 (audio engine and its hooks)
- 031 (USB verdict)
- 035 (mode manager)
- If 031 says device audio is `not possible`, the worker builds nothing and reports that

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Descriptor offers 16/24-bit stereo only; 176.4/192 kHz are 16-bit only because of USB full speed
